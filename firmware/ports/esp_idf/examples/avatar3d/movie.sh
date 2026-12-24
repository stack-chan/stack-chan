#!/bin/bash
set -eu
bash preview.sh
ffmpeg -loglevel error -y -f rawvideo -pixel_format rgb565le -video_size 480x480 -framerate 25 -i hands.raw -c:v libx264 -crf 13 -pix_fmt yuv420p -movflags +faststart scenes.mp4
ffprobe -v error -show_entries stream=width,height,duration,nb_frames,avg_frame_rate scenes.mp4
