#ifndef FS_H
#define FS_H

#include <stdint.h>

void fs_init(void);
void fs_format(void);
void fs_ls(void);
void fs_write(const char* filename, const char* text);
void fs_cat(const char* filename);
void fs_rm(const char* filename);
void fs_exec(const char* filename);


#endif

