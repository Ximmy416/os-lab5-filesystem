#ifndef _NEWFS_H_
#define _NEWFS_H_

#define FUSE_USE_VERSION 26
#include "stdio.h"
#include "stdlib.h"
#include <unistd.h>
#include "fcntl.h"
#include "string.h"
#include "fuse.h"
#include <stddef.h>
#include "ddriver.h"
#include "errno.h"
#include "types.h"
#include "stdint.h"

#define NEWFS_MAGIC           0x4E455746//NEWF的ASCII码   /* TODO: Define by yourself */
#define NEWFS_DEFAULT_PERM    0777   /* 全权限打开 */

/*
*布局宏
*/
#define NEWFS_BLK_SZ          1024
#define NEWFS_BLKS_TOTAL      4096

//所占块数
#define NEWFS_SUPER_BLKS      1
#define NEWFS_INODE_MAP_BLKS  1
#define NEWFS_DATA_MAP_BLKS   1
#define NEWFS_INODE_BLKS      73    /* 584 个 128 B inode，8 个/块 */
#define NEWFS_DATA_BLKS       4020

#define NEWFS_INODE_MAX       584 //整个文件系统最多 584 个 inode
#define NEWFS_ROOT_INO        0 //根目录的 inode 编号是 0

//偏移
#define NEWFS_SUPER_OFFSET    0
#define NEWFS_INODE_MAP_OFFSET (NEWFS_SUPER_OFFSET + NEWFS_SUPER_BLKS)
#define NEWFS_DATA_MAP_OFFSET  (NEWFS_INODE_MAP_OFFSET + NEWFS_INODE_MAP_BLKS)
#define NEWFS_INODE_OFFSET     (NEWFS_DATA_MAP_OFFSET + NEWFS_DATA_MAP_BLKS)
#define NEWFS_DATA_OFFSET      (NEWFS_INODE_OFFSET + NEWFS_INODE_BLKS)

/*
*错误码
*/
#define NEWFS_ERROR_NONE      0 //成功，没有错误
#define NEWFS_ERROR_ACCESS    EACCES //权限不足
#define NEWFS_ERROR_SEEK      ESPIPE //不支持 lseek
#define NEWFS_ERROR_ISDIR     EISDIR //把目录当成普通文件读写
#define NEWFS_ERROR_NOTDIR    ENOTDIR //目标不是目录
#define NEWFS_ERROR_NOSPACE   ENOSPC //磁盘已满
#define NEWFS_ERROR_EXISTS    EEXIST //文件 / 目录已经存在
#define NEWFS_ERROR_NOTFOUND  ENOENT //文件或路径不存在
#define NEWFS_ERROR_UNSUPPORTED ENXIO //操作不支持
#define NEWFS_ERROR_IO        EIO //IO 错误
#define NEWFS_ERROR_INVAL     EINVAL //参数非法

/******************************************************************************
* SECTION: newfs.c
*******************************************************************************/
void* 			   newfs_init(struct fuse_conn_info *);
void  			   newfs_destroy(void *);
int   			   newfs_mkdir(const char *, mode_t);
int   			   newfs_getattr(const char *, struct stat *);
int   			   newfs_readdir(const char *, void *, fuse_fill_dir_t, off_t,
						                struct fuse_file_info *);
int   			   newfs_mknod(const char *, mode_t, dev_t);
int   			   newfs_write(const char *, const char *, size_t, off_t,
					                  struct fuse_file_info *);
int   			   newfs_read(const char *, char *, size_t, off_t,
					                 struct fuse_file_info *);
int   			   newfs_access(const char *, int);
int   			   newfs_unlink(const char *);
int   			   newfs_rmdir(const char *);
int   			   newfs_rename(const char *, const char *);
int   			   newfs_utimens(const char *, const struct timespec tv[2]);
int   			   newfs_truncate(const char *, off_t);

int   			   newfs_open(const char *, struct fuse_file_info *);
int   			   newfs_opendir(const char *, struct fuse_file_info *);

#endif  /* _newfs_H_ */