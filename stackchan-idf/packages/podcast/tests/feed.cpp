#include "../feed.hpp"
#include <cassert>
#include <string>
bool parse(podcast::Feed& f,const std::string& input) {
    f.reset();
    for (unsigned char c:input) if (!f.push(&c,1)) return false;
    return f.finish();
}
int main() {
    podcast::Feed feed;
    const std::string start="<rss version='2.0'><channel>", end="</channel></rss>";
    const std::string enclosure="<enclosure url='https://example.test/file.MP3?a=1&amp;b=2'/>";
    const std::string item="<item><title><![CDATA[番組]]> &amp; 1</title><guid>x</guid><itunes:duration>01:08</itunes:duration>"+enclosure+"</item>";
    assert(parse(feed,start+item+item+end));
    assert(feed.count==1 && std::string(feed.items[0].title.bytes)=="番組 & 1");
    assert(feed.items[0].seconds==68 && std::string(feed.items[0].url.bytes)=="https://example.test/file.MP3?a=1&b=2");
    std::string items;
    for (int i=0;i<24;++i) items+="<item><guid>"+std::to_string(i)+"</guid>"+enclosure+"</item>";
    assert(parse(feed,start+items+end) && feed.count==20);
    assert(!parse(feed,"<rss version='1.0'><channel/></rss>"));
    assert(!parse(feed,start+item));
    assert(!parse(feed,start+"<item></channel></rss>"));
    assert(!parse(feed,start+"</channel><channel/></rss>"));
}
