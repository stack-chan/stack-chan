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
    struct Candidate {
        Field<2048> url;
        unsigned rank{};
        void clear() {
            rank = 0;
            url.clear();
        }
    } channelArt_, episodeArt_;
    Field<2048> imageUrl_;
    Field<80> imageType_;
    char imagePool_[16384]{};
    unsigned imageBytes_{1};
    bool inItem_{};
    uint16_t imageRef(const Candidate& candidate) {
        if (!candidate.rank || !resolved_.resolve(candidate.url.bytes, base_.size ? base_.bytes : nullptr))
            return 0;
        for (unsigned offset = 1; offset < imageBytes_;) {
            if (equal(imagePool_ + offset, resolved_.bytes))
                return uint16_t(offset);
            while (imagePool_[offset++]) {
            }
        }
        if (resolved_.size + 1 > sizeof(imagePool_) - imageBytes_)
            return 0;
        auto offset = imageBytes_;
        for (unsigned i = 0; i <= resolved_.size; ++i)
            imagePool_[imageBytes_++] = resolved_.bytes[i];
        return uint16_t(offset);
    }
    void captureImage(Tag tag) {
        unsigned rank = tag == Tag::itunesImage    ? 4
                        : tag == Tag::thumbnail    ? 3
                        : tag == Tag::mediaContent ? 2
                                                   : 1;
        auto& result = inItem_ ? episodeArt_ : channelArt_;
        if (rank <= result.rank || !imageUrl_.used || imageUrl_.overflow)
            return;
        if (tag == Tag::mediaContent &&
            (imageType_.used < 6 || __builtin_memcmp(imageType_.bytes, "image/", 6) != 0))
            return;
        result.url.clear();
        result.url.append(imageUrl_.bytes);
        result.rank = rank;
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
    void add() {
        if (!item_.url.used || item_.url.overflow || item_.guid.overflow || count==20) return;
        if (!equal(type_.bytes,"audio/mpeg") &&
            ((type_.used && !equal(type_.bytes,"application/octet-stream")) || !isMp3(item_.url.bytes))) return;
        if (!resolved_.resolve(item_.url.bytes, base_.size ? base_.bytes : nullptr) ||
            resolved_.size >= sizeof(item_.url.bytes))
            return;
        item_.url.clear();
        item_.url.append(resolved_.bytes);
        for (unsigned i=0;i<count;++i)
            if (item_.guid.used ? equal(items[i].guid.bytes,item_.guid.bytes) :
                (!items[i].guid.used && equal(items[i].url.bytes,item_.url.bytes))) return;
        if (!item_.title.used) item_.title.append("(untitled)");
        item_.seconds=duration(duration_.bytes);
        item_.artwork = imageRef(episodeArt_);
        items[count++]=item_;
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
                episodeArt_.clear();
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
                imageUrl_.clear();
                imageType_.clear();
            }
            tags_[depth_++]=next;
        } else if (event==YXML_ELEMEND) {
            if (!depth_) return false;
            if (parent == Tag::itunesImage || parent == Tag::thumbnail || parent == Tag::mediaContent ||
                parent == Tag::imageUrl)
                captureImage(parent);
            if (parent == Tag::item) {
                add();
                inItem_ = false;
            }
            if (parent == Tag::channel)
                channelArtwork = imageRef(channelArt_);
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
                imageUrl_.append(xml_.data);
            if (attr_ == Attr::imageType)
                imageType_.append(xml_.data);
        } else if (event==YXML_ATTREND && attr_==Attr::version) version_=equal(versionText_.bytes,"2.0");
        else if (event==YXML_CONTENT) {
            if (parent==Tag::title) item_.title.append(xml_.data);
            if (parent==Tag::duration) duration_.append(xml_.data);
            if (parent==Tag::guid) item_.guid.append(xml_.data);
            if (parent == Tag::imageUrl)
                imageUrl_.append(xml_.data);
        }
        return true;
    }
public:
    Episode items[20]{};
    unsigned count{};
    uint32_t generation{};
    uint16_t channelArtwork{};
    const char* artwork(uint16_t offset) const {
        return offset && offset < imageBytes_ ? imagePool_ + offset : nullptr;
    }
    bool base(const char* url) { return base_.resolve(url); }
    void reset() {
        ++generation;
        base_.size = 0;
        imageBytes_ = 1;
        inItem_ = false;
        channelArtwork = 0;
        channelArt_.clear();
        episodeArt_.clear();
        depth_=channels_=total_=count=0;
        failed_=version_=false;
        versionText_.clear();
        yxml_init(&xml_,stack_,sizeof(stack_));
    }
    bool push(const uint8_t* bytes,unsigned n) {
        if (failed_ || n>256*1024-total_) { failed_=true; return false; }
        total_+=n;
        for (unsigned i=0;i<n;++i) {
            auto event=yxml_parse(&xml_,bytes[i]);
            if (event<0 || (event && !token(event))) {failed_=true;return false;}
        }
        return true;
    }
    bool finish() const { return !failed_ && !depth_ && version_ && channels_==1 &&
        yxml_eof(const_cast<yxml_t*>(&xml_))==YXML_OK; }
};
}
