# Video (iPod Classic 6G)

PodBox plays H.264 video on the iPod Classic 6G with the chip Apple's own
firmware uses. The code is the `h264_player` plugin from Rockbox (David
Cormier), moved into the core because PodBox has no plugin system.

## Playing

- Put videos in a folder named `Videos` and open **Videos** from the main menu,
  or pick any `.mp4`, `.m4v` or `.mov` file in the file browser.
- Play/Pause pauses. Volume buttons change the volume. Previous and Next seek
  10 seconds. Menu opens the player menu. Stop exits.
- A resume point is saved when you stop before the last five percent.

## What plays

H.264 **Baseline** profile, level 3.0 or lower, up to 640x480, with AAC-LC
audio. Main and High profile files do not play. Convert them on a Mac:

    tools/ipod-video.sh input.mkv [output.mp4]

## Notes

- Classic 6G only. The 7G and the iPod Video have no decoder driver.
- `.mp4` is no longer an audio file type on this model, so an `.mp4` goes to
  the video player. `.m4a` and `.m4b` still play as audio.
- The Videos row is on by default and shows only while `/Videos` exists.
