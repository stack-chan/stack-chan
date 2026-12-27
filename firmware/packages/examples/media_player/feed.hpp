#pragma once
#include "stackchan/media_url.hpp"
#include "xml/yxml.h"
#include <stdint.h>

namespace podcast {
inline bool equal(const char* a,const char* b) {
    while (*a && *a == *b) { ++a; ++b; }
    return *a == *b;
}
template<unsigned N> struct Field {
    char bytes[N]{};
    unsigned used{};
    bool overflow{};
    void clear() { used=0; bytes[0]=0; overflow=false; }
    void append(const char* text) {
        while (*text) {
            if (used+1 == N) { overflow=true; break; }
            bytes[used++]=*text++;
        }
        bytes[used]=0;
    }
};
struct Episode {
    Field<128> title;
    Field<1024> url;
    Field<192> guid;
    uint32_t seconds{};
    uint16_t artwork{};
};
class Feed {
    enum class Tag : uint8_t {
        other,
        rss,
        channel,
        item,
        title,
        enclosure,
        guid,
        duration,
        itunesImage,
        thumbnail,
        mediaContent,
        image,
        imageUrl
    };
    enum class Attr : uint8_t { none, version, type, url, imageSource, imageType };
    yxml_t xml_{};
    char stack_[2048]{};
    Tag tags_[32]{};
    unsigned depth_{}, channels_{}, total_{};
    bool version_{}, failed_{}, enclosure_{};
    Attr attr_{};
    Field<32> type_, duration_;
    Field<8> versionText_;
    Episode item_{};
    stackchan::media::Url base_, resolved_;
    stackchan::media::UrlResolution resolution_;
    // NOLINTNEXTLINE(performance-enum-size) - Preserve the verified COM12 binary.
    enum class Work {
        idle,
        base,
        prepareEpisode,
        resolveEpisode,
        copyEpisode,
        dedup,
        startImage,
        resolveImage,
        findImage,
        copyImage
    };
    Work work_{};
    unsigned offset_{}, index_{};
    struct Candidate {
        unsigned rank{}, slot{};
    } channelArt_, episodeArt_;
    Field<2048> imageUrls_[3];
    unsigned imageSlot_{};
    Field<80> imageType_;
    char imagePool_[16384]{};
    struct Image {
        uint16_t offset, size;
    };
    Image images_[21]{};
    unsigned imageBytes_{1}, imageCount_{};
    bool inItem_{}, channelImage_{};

    void captureImage(Tag tag) {
        unsigned rank = tag == Tag::itunesImage    ? 4
                        : tag == Tag::thumbnail    ? 3
                        : tag == Tag::mediaContent ? 2
                                                   : 1;
        auto& candidate = inItem_ ? episodeArt_ : channelArt_;
        const auto& url = imageUrls_[imageSlot_];
        if (rank <= candidate.rank || !url.used || url.overflow)
            return;
        if (tag == Tag::mediaContent &&
            (imageType_.used < 6 || __builtin_memcmp(imageType_.bytes, "image/", 6) != 0))
            return;
        auto previous = candidate.slot;
        candidate = {rank, imageSlot_};
        imageSlot_ = previous;
    }
    static bool isMp3(const char* url) {
        unsigned end=0;
        while (url[end] && url[end]!='?' && url[end]!='#') ++end;
        return end>=4 && url[end-4]=='.' && (url[end-3]|32)=='m' &&
            (url[end-2]|32)=='p' && url[end-1]=='3';
    }
    static uint32_t duration(const char* p) {
        uint32_t value=0,part=0;
        unsigned digits=0,fields=0;
        for (;;) {
            if (*p >= '0' && *p <= '9') {
                if (part>1000000) return 0;
                part=10*part+uint32_t(*p++-'0'); ++digits;
            } else {
                if (!digits || (fields && (digits!=2 || part>=60))) return 0;
                if (value>1000000) return 0;
                value=value*60+part;
                if (!*p || *p=='.') return value;
                if (*p++!=':' || ++fields>2) return 0;
                digits=part=0;
            }
        }
    }
    using Resolution = stackchan::media::UrlResolution;
    static unsigned block(unsigned remaining) { return remaining > 64 ? 64 : remaining; }

    void finishImage(uint16_t image) {
        if (channelImage_) {
            channelArtwork = image;
        } else {
            item_.artwork = image;
            items[count++] = item_;
        }
        work_ = Work::idle;
    }

    bool compare(const char* a, const char* b, unsigned size) {
        auto n = block(size - offset_);
        if (__builtin_memcmp(a + offset_, b + offset_, n) != 0) {
            ++index_;
            offset_ = 0;
            return false;
        }
        offset_ += n;
        return offset_ == size;
    }

    bool advanceWork() {
        switch (work_) {
        case Work::base: {
            auto result = resolution_.advance();
            if (result != Resolution::Result::pending)
                work_ = Work::idle;
            return result != Resolution::Result::invalid;
        }
        case Work::prepareEpisode:
            if (!item_.url.used || item_.url.overflow || item_.guid.overflow || count == 20 ||
                (!equal(type_.bytes, "audio/mpeg") &&
                 ((type_.used && !equal(type_.bytes, "application/octet-stream")) ||
                  !isMp3(item_.url.bytes)))) {
                work_ = Work::idle;
                break;
            }
            resolution_.start(resolved_, item_.url.bytes, base_.size ? base_.bytes : nullptr);
            work_ = Work::resolveEpisode;
            break;
        case Work::resolveEpisode: {
            auto result = resolution_.advance();
            if (result == Resolution::Result::pending)
                break;
            if (result == Resolution::Result::invalid || resolved_.size >= sizeof(item_.url.bytes)) {
                work_ = Work::idle;
                break;
            }
            offset_ = 0;
            work_ = Work::copyEpisode;
            break;
        }
        case Work::copyEpisode: {
            unsigned size = resolved_.size + 1;
            auto n = block(size - offset_);
            __builtin_memcpy(item_.url.bytes + offset_, resolved_.bytes + offset_, n);
            offset_ += n;
            if (offset_ == size) {
                item_.url.used = resolved_.size;
                index_ = offset_ = 0;
                work_ = Work::dedup;
            }
            break;
        }
        case Work::dedup:
            if (index_ == count) {
                if (!item_.title.used)
                    item_.title.append("(untitled)");
                item_.seconds = duration(duration_.bytes);
                work_ = Work::startImage;
            } else {
                const auto& previous = items[index_];
                if (item_.guid.used && item_.guid.used == previous.guid.used) {
                    if (compare(item_.guid.bytes, previous.guid.bytes, item_.guid.used))
                        work_ = Work::idle;
                } else if (!item_.guid.used && !previous.guid.used && item_.url.used == previous.url.used) {
                    if (compare(item_.url.bytes, previous.url.bytes, item_.url.used))
                        work_ = Work::idle;
                } else {
                    ++index_;
                    offset_ = 0;
                }
            }
            break;
        case Work::startImage: {
            const auto& candidate = channelImage_ ? channelArt_ : episodeArt_;
            if (!candidate.rank) {
                finishImage(0);
                break;
            }
            resolution_.start(resolved_, imageUrls_[candidate.slot].bytes,
                              base_.size ? base_.bytes : nullptr);
            work_ = Work::resolveImage;
            break;
        }
        case Work::resolveImage: {
            auto result = resolution_.advance();
            if (result == Resolution::Result::invalid)
                finishImage(0);
            else if (result == Resolution::Result::ready) {
                offset_ = index_ = 0;
                work_ = Work::findImage;
            }
            break;
        }
        case Work::findImage:
            if (index_ == imageCount_) {
                if (resolved_.size + 1 > sizeof(imagePool_) - imageBytes_)
                    finishImage(0);
                else
                    work_ = Work::copyImage;
            } else {
                const auto& image = images_[index_];
                if (image.size != resolved_.size) {
                    ++index_;
                    offset_ = 0;
                } else if (compare(imagePool_ + image.offset, resolved_.bytes, image.size)) {
                    finishImage(uint16_t(index_ + 1));
                }
            }
            break;
        case Work::copyImage: {
            unsigned size = resolved_.size + 1;
            auto n = block(size - offset_);
            __builtin_memcpy(imagePool_ + imageBytes_ + offset_, resolved_.bytes + offset_, n);
            offset_ += n;
            if (offset_ == size) {
                images_[imageCount_++] = {uint16_t(imageBytes_), uint16_t(resolved_.size)};
                imageBytes_ += size;
                finishImage(uint16_t(imageCount_));
            }
            break;
        }
        case Work::idle:
            break;
        }
        return true;
    }

    bool token(yxml_ret_t event) {
        auto parent = depth_ ? tags_[depth_-1] : Tag::other;
        if (event==YXML_ELEMSTART) {
            if (depth_==32) return false;
            const auto* name=xml_.elem;
            Tag next=Tag::other;
            if (!depth_) { if (!equal(name,"rss")) return false; next=Tag::rss; }
            else if (parent==Tag::rss && equal(name,"channel")) { next=Tag::channel; if (++channels_!=1) return false; }
            else if (parent==Tag::channel && equal(name,"item")) {
                next=Tag::item; item_.url.clear(); item_.title.clear(); item_.guid.clear();
                inItem_ = true;
                episodeArt_.rank = 0;
                type_.clear(); duration_.clear(); enclosure_=false;
            } else if (parent==Tag::item) {
                if (equal(name,"title")) next=Tag::title;
                if (equal(name,"guid")) next=Tag::guid;
                if (equal(name,"itunes:duration")) next=Tag::duration;
                if (!enclosure_ && equal(name,"enclosure")) {next=Tag::enclosure; enclosure_=true;}
            }
            if (parent == Tag::item || parent == Tag::channel) {
                if (equal(name, "itunes:image"))
                    next = Tag::itunesImage;
                if (equal(name, "media:thumbnail"))
                    next = Tag::thumbnail;
                if (equal(name, "media:content"))
                    next = Tag::mediaContent;
                if (equal(name, "image"))
                    next = Tag::image;
            } else if (parent == Tag::image && equal(name, "url"))
                next = Tag::imageUrl;
            if (next == Tag::itunesImage || next == Tag::thumbnail || next == Tag::mediaContent ||
                next == Tag::imageUrl) {
                imageUrls_[imageSlot_].clear();
                imageType_.clear();
            }
            tags_[depth_++]=next;
        } else if (event==YXML_ELEMEND) {
            if (!depth_) return false;
            if (parent == Tag::itunesImage || parent == Tag::thumbnail || parent == Tag::mediaContent ||
                parent == Tag::imageUrl)
                captureImage(parent);
            if (parent == Tag::item) {
                channelImage_ = false;
                work_ = Work::prepareEpisode;
                inItem_ = false;
            }
            if (parent == Tag::channel) {
                channelImage_ = true;
                work_ = Work::startImage;
            }
            --depth_;
        } else if (event==YXML_ATTRSTART) {
            attr_=Attr::none;
            if (parent==Tag::rss && equal(xml_.attr,"version")) attr_=Attr::version;
            if (parent==Tag::enclosure && equal(xml_.attr,"url")) attr_=Attr::url;
            if (parent==Tag::enclosure && equal(xml_.attr,"type")) attr_=Attr::type;
            if (parent == Tag::itunesImage && equal(xml_.attr, "href"))
                attr_ = Attr::imageSource;
            if ((parent == Tag::thumbnail || parent == Tag::mediaContent) && equal(xml_.attr, "url"))
                attr_ = Attr::imageSource;
            if (parent == Tag::mediaContent && equal(xml_.attr, "type"))
                attr_ = Attr::imageType;
        } else if (event==YXML_ATTRVAL) {
            if (attr_==Attr::url) item_.url.append(xml_.data);
            if (attr_==Attr::type) type_.append(xml_.data);
            if (attr_==Attr::version) versionText_.append(xml_.data);
            if (attr_ == Attr::imageSource)
                imageUrls_[imageSlot_].append(xml_.data);
            if (attr_ == Attr::imageType)
                imageType_.append(xml_.data);
        } else if (event==YXML_ATTREND && attr_==Attr::version) version_=equal(versionText_.bytes,"2.0");
        else if (event==YXML_CONTENT) {
            if (parent==Tag::title) item_.title.append(xml_.data);
            if (parent==Tag::duration) duration_.append(xml_.data);
            if (parent==Tag::guid) item_.guid.append(xml_.data);
            if (parent == Tag::imageUrl)
                imageUrls_[imageSlot_].append(xml_.data);
        }
        return true;
    }
public:
    Episode items[20]{};
    unsigned count{};
    uint32_t generation{};
    uint16_t channelArtwork{};
    struct Artwork {
        const char* bytes{};
        unsigned size{};
    };
    Artwork artwork(uint16_t id) const {
        if (!id || id > imageCount_)
            return {};
        const auto& image = images_[id - 1];
        return {imagePool_ + image.offset, image.size};
    }
    void startBase(const char* url) {
        resolution_.start(base_, url);
        work_ = Work::base;
    }
    bool base(const char* url) {
        startBase(url);
        while (pending())
            if (!advance())
                return false;
        return true;
    }
    bool pending() const { return work_ != Work::idle; }
    bool advance() {
        if (!advanceWork())
            failed_ = true;
        return !failed_;
    }
    void reset() {
        ++generation;
        base_.size = 0;
        imageBytes_ = 1;
        imageCount_ = 0;
        imageSlot_ = 0;
        inItem_ = false;
        channelArtwork = 0;
        channelArt_ = {0, 1};
        episodeArt_ = {0, 2};
        work_ = Work::idle;
        depth_=channels_=total_=count=0;
        failed_=version_=false;
        versionText_.clear();
        yxml_init(&xml_,stack_,sizeof(stack_));
    }
    // A close tag can start a URL job. Leave the rest of this HTTP chunk
    // untouched until the job finishes and the parser can reuse its fields.
    bool consume(const uint8_t* bytes, unsigned size, unsigned& consumed) {
        consumed = 0;
        if (failed_ || size > 256 * 1024 - total_) {
            failed_ = true;
            return false;
        }
        while (consumed < size && !pending()) {
            auto event = yxml_parse(&xml_, bytes[consumed++]);
            ++total_;
            if (event < 0 || (event && !token(event))) {
                failed_ = true;
                return false;
            }
        }
        return true;
    }
    bool push(const uint8_t* bytes, unsigned size) {
        if (!size)
            return !failed_;
        unsigned offset = 0;
        do {
            unsigned consumed;
            if (!consume(bytes + offset, size - offset, consumed))
                return false;
            offset += consumed;
            while (pending())
                if (!advance())
                    return false;
        } while (offset < size);
        return true;
    }
    bool finish() const {
        return !failed_ && !pending() && !depth_ && version_ && channels_ == 1 &&
               yxml_eof(const_cast<yxml_t*>(&xml_)) == YXML_OK;
    }
};
}
