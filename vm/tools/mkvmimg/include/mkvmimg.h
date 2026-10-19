/*
 * mkvmimg.h - Nebulon VM disk image tool surface.
 */

#ifndef MKVMIMG_H
#define MKVMIMG_H

#define MKVMIMG_TOOL_VERSION "1.0.0"

void mkvmimg_usage(const char *prog);
int  mkvmimg_cmd_create(const char *path);
int  mkvmimg_cmd_verify(const char *path);
int  mkvmimg_cmd_info(const char *path);

#endif /* MKVMIMG_H */
