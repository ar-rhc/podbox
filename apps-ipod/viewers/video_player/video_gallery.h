#ifndef VIDEO_GALLERY_H
#define VIDEO_GALLERY_H
/* The Videos sub-menu (Carousel, Grid, File list) and the two poster views.
 * Returns a GO_TO_* screen code; VIDEO_GALLERY_FILES means the caller should
 * open /Videos/ in the file browser. */
#define VIDEO_GALLERY_FILES  0x7fff
int video_gallery_run(void);
#endif
