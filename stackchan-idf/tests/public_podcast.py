"""Probe the standalone Podcast's public ugo feed on a PC with Python and FFmpeg."""

import argparse
import hashlib
import json
import re
import subprocess
import urllib.request
import xml.etree.ElementTree as ET
from datetime import datetime, timezone
from urllib.parse import urljoin, urlsplit

FEED = "https://anchor.fm/s/10bcbfa14/podcast/rss"
IMAGE = "{http://www.itunes.com/dtds/podcast-1.0.dtd}image"


class Redirects(urllib.request.HTTPRedirectHandler):
    def __init__(self):
        self.hops = []

    def redirect_request(self, req, fp, code, msg, headers, newurl):
        self.hops.append([code, urlsplit(newurl).hostname])
        return super().redirect_request(req, fp, code, msg, headers, newurl)


def fetch(url, limit, sample=False):
    redirects = Redirects()
    opener = urllib.request.build_opener(redirects)
    headers = {"Range": f"bytes=0-{limit - 1}"} if sample else {}
    with opener.open(urllib.request.Request(url, headers=headers), timeout=30) as response:
        data = response.read(limit + 1)
        metadata = {}
        if sample:
            if not redirects.hops:
                raise ValueError("Audio enclosure did not redirect")
            if response.status != 206:
                raise ValueError(f"Expected HTTP 206 for audio, got {response.status}")
            content_range = response.headers.get("Content-Range", "")
            match = re.fullmatch(r"bytes 0-(\d+)/(\d+|\*)", content_range, re.I)
            if not match or int(match[1]) != limit - 1 or len(data) != limit:
                raise ValueError(f"Invalid audio range {content_range!r} for {len(data)} bytes")
            if match[2] != "*" and int(match[2]) < limit:
                raise ValueError(f"Invalid total size in {content_range!r}")
            metadata["content_range"] = content_range
        if len(data) > limit:
            raise ValueError(f"Resource exceeds {limit} bytes")
        return (
            data,
            response.url,
            dict(
                **metadata,
                status=response.status,
                hops=redirects.hops,
                bytes=len(data),
                sha256=hashlib.sha256(data).hexdigest(),
            ),
        )


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--guid", help="Select a measured episode still present in the feed")
    guid = parser.parse_args().guid
    feed, base, rss = fetch(FEED, 256 * 1024)
    channel = ET.fromstring(feed).find("channel")
    item = next(
        i
        for i in channel.findall("item")
        if (guid is None or i.findtext("guid") == guid)
        and i.find("enclosure") is not None
        and i.find("enclosure").get("type") == "audio/mpeg"
    )
    cover = item.find(IMAGE)
    if cover is None:
        cover = channel.find(IMAGE)
    artwork = cover.get("href") if cover is not None else channel.findtext("image/url")
    image, _, art = fetch(urljoin(base, artwork), 2 * 1024 * 1024)
    audio, _, episode = fetch(
        urljoin(base, item.find("enclosure").get("url")), 512 * 1024, sample=True
    )
    for data, options, length in [
        (
            image,
            ["-frames:v", "1", "-vf", "scale=64:64", "-pix_fmt", "rgb24", "-f", "rawvideo"],
            64 * 64 * 3,
        ),
        (audio, ["-t", "3", "-ar", "16000", "-ac", "1", "-f", "s16le"], 96000),
    ]:
        output = subprocess.run(
            ["ffmpeg", "-v", "error", "-i", "pipe:0", *options, "pipe:1"],
            input=data,
            capture_output=True,
            check=True,
        ).stdout
        if len(output) != length or not any(output):
            raise ValueError(f"Unexpected decoded output ({len(output)} bytes)")
    print(
        json.dumps(
            dict(
                utc=datetime.now(timezone.utc).isoformat(),
                show=channel.findtext("title"),
                title=item.findtext("title"),
                guid=item.findtext("guid"),
                rss=rss,
                artwork=art,
                audio_prefix=episode,
            ),
            indent=2,
        )
    )


if __name__ == "__main__":
    main()
