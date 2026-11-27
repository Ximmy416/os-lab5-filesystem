#ifndef _TYPES_H_
#define _TYPES_H_

#define MAX_NAME_LEN    128

#include <stdint.h>

typedef enum newfs_file_type {
    NEWFS_REG_FILE = 0,// 普通文件
    NEWFS_DIR      = 1// 目录文件
} newfs_file_type;

/*
*In-Mem 结构
*/
struct custom_options {
	const char*        device;
};

struct newfs_dentry;
struct newfs_inode;

struct newfs_super {
    uint32_t magic;
    int      fd;
    /* TODO: Define yourself */
    int sz_io;// 单次IO大小：512
    int sz_disk;// 磁盘总容量（字节）
    int sz_blks;// 逻辑块大小：1024

    // 各个区域在磁盘上的偏移和占用块数量
    int super_offset, super_blks;
    int inode_map_offset, inode_map_blks;
    int data_map_offset, data_map_blks;
    int inode_offset, inode_blks;
    int data_offset, data_blks;

    int inode_max;// 最大inode数量：584
    int root_ino;// 根目录的 inode 编号

    uint8_t *map_inode;// inode位图，加载到内存的缓存指针
    uint8_t *map_data;// 数据块位图，加载到内存的缓存指针

    struct newfs_dentry *root_dentry;// 根目录的dentry
};

struct newfs_inode {
    uint32_t ino;
    /* TODO: Define yourself */
    uint32_t size;// 文件字节大小
    uint32_t nlink;// 硬链接计数：有多少个目录项指向这个inode
    newfs_file_type ftype;// 文件类型
    uint32_t dir_cnt; // 仅目录用：这个目录下面有多少个子目录项
    uint32_t block_pointer[6];// 直接块指针数组
    struct newfs_dentry *dentry;// 指向【自身对应的目录项】
    struct newfs_dentry *dentrys;// 子目录项链表的头指针
};

struct newfs_dentry {
    char     name[MAX_NAME_LEN];
    uint32_t ino;
    /* TODO: Define yourself */
    newfs_file_type ftype;
    struct newfs_inode *inode;// 直接指向内存中的 inode
    struct newfs_dentry *parent;// 父目录的 dentry
    struct newfs_dentry *brother;// 兄弟目录项
};

/*
*to-Disk 结构
*/
struct newfs_super_d {
    uint32_t magic;

    uint32_t sz_blks;
    uint32_t blks_nums;//总块数，4096（4MB 盘）

    // 各个区域在磁盘上的偏移和占用块数量
    int super_offset, super_blks;
    int inode_map_offset, inode_map_blks;
    int data_map_offset, data_map_blks;
    int inode_offset, inode_blks;
    int data_offset, data_blks;

    int inode_max;// 最大inode数量：584
    int root_ino;// 根目录的 inode 编号
};

struct newfs_inode_d {
    uint32_t ino;
    uint32_t size;// 文件字节大小
    uint32_t nlink;// 硬链接计数：有多少个目录项指向这个inode
    newfs_file_type ftype;// 文件类型
    uint32_t dir_cnt; // 仅目录用：这个目录下面有多少个子目录项
    uint32_t block_pointer[6];// 直接块指针数组
    uint8_t  reserved[84];//保留填充位
};

struct newfs_dentry_d {
    uint32_t ino;
    uint32_t ftype;
    char name[MAX_NAME_LEN];
};
#endif /* _TYPES_H_ */