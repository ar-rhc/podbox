#ifndef VIDEO_PLAYER_H
#define VIDEO_PLAYER_H
/* Play an H.264 Baseline / AAC-LC MP4 on the iPod Classic 6G's hardware
 * decoder. Returns a GO_TO_* screen code. */
int video_player(const char *path);
#endif
