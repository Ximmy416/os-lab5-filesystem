#define _XOPEN_SOURCE 700

#include "newfs.h"
#include "bonus.h"

/******************************************************************************
* SECTION: 宏定义
*******************************************************************************/
#define OPTION(t, p)        { t, offsetof(struct custom_options, p), 1 }

/******************************************************************************
* SECTION: 全局变量
*******************************************************************************/
static const struct fuse_opt option_spec[] = {		/* 用于FUSE文件系统解析参数 */
	OPTION("--device=%s", device),
	FUSE_OPT_END
};

struct custom_options newfs_options;			 /* 全局选项 */
struct newfs_super super;
/******************************************************************************
* SECTION: FUSE操作定义
*******************************************************************************/
static struct fuse_operations operations = {
	.init = newfs_init,						 /* mount文件系统 */
	.destroy = newfs_destroy,				 /* umount文件系统 */
	.mkdir = newfs_mkdir,					 /* 建目录，mkdir */
	.getattr = newfs_getattr,				 /* 获取文件属性，类似stat，必须完成 */
	.readdir = newfs_readdir,				 /* 填充dentrys */
	.mknod = newfs_mknod,					 /* 创建文件，touch相关 */
	.write = NULL,								  	 /* 写入文件 */
	.read = newfs_read,                         /* 附加题一：未完成时返回 ENOSYS */
	.utimens = newfs_utimens,				 /* 修改时间，忽略，避免touch报错 */
	.truncate = NULL,						  		 /* 改变文件大小 */
	.unlink = NULL,							  		 /* 删除文件 */
	.rmdir	= NULL,							  		 /* 删除目录， rm -r */
	.rename = NULL,							  		 /* 重命名，mv */

	.open = NULL,
	.opendir = NULL,
	.access = NULL
};
/******************************************************************************
* SECTION: 必做函数实现
*******************************************************************************/
/**
 * @brief 挂载（mount）文件系统
 *
 * @param conn_info 可忽略，一些建立连接相关的信息
 * @return void*
 */

static int newfs_io_read(int offset, void *out, int size) {
	//从磁盘镜像字节偏移 offset读取 size 字节，放到 out
    int io = super.sz_io;
    int off_al = (offset / io) * io;// 把offset向下取整到512对齐的起始偏移
    int bias = offset - off_al;
    int sz_al = ((size + bias + io - 1) / io) * io;//一共读多大块
    int i;
    char *tmp;

    if (size <= 0) {
        return NEWFS_ERROR_NONE;
    }

    tmp = (char *)malloc(sz_al);
    if (tmp == NULL) {
        return -NEWFS_ERROR_NOSPACE;
    }

    if (ddriver_seek(super.fd, off_al, SEEK_SET) < 0) {
        free(tmp);
        return -NEWFS_ERROR_IO;
    }
    for (i = 0; i < sz_al; i += io) {
        if (ddriver_read(super.fd, tmp + i, io) < 0) {
            free(tmp);
            return -NEWFS_ERROR_IO;
        }
    }

    memcpy(out, tmp + bias, size);
    free(tmp);
    return NEWFS_ERROR_NONE;
}

static int newfs_io_write(int offset, const void *in, int size) {
    int io = super.sz_io;
    int off_al = (offset / io) * io;
    int bias = offset - off_al;
    int sz_al = ((size + bias + io - 1) / io) * io;
    int i;
    char *tmp;

    if (size <= 0) {
        return NEWFS_ERROR_NONE;
    }

    tmp = (char *)malloc(sz_al);
    if (tmp == NULL) {
        return -NEWFS_ERROR_NOSPACE;
    }

    /* 先读出整段，再改中间的字节，保证块内其它数据不被破坏 */
    if (ddriver_seek(super.fd, off_al, SEEK_SET) < 0) {
        free(tmp);
        return -NEWFS_ERROR_IO;
    }
    for (i = 0; i < sz_al; i += io) {
        if (ddriver_read(super.fd, tmp + i, io) < 0) {
            free(tmp);
            return -NEWFS_ERROR_IO;
        }
    }
    memcpy(tmp + bias, in, size);//修改我们要写的那一段

    if (ddriver_seek(super.fd, off_al, SEEK_SET) < 0) {
        free(tmp);
        return -NEWFS_ERROR_IO;
    }
    for (i = 0; i < sz_al; i += io) {
        if (ddriver_write(super.fd, tmp + i, io) < 0) {
            free(tmp);
            return -NEWFS_ERROR_IO;
        }
    }

    free(tmp);
    return NEWFS_ERROR_NONE;
}

static uint32_t newfs_ino_offset(uint32_t ino) {
	//inode 偏移 = inode 区起始块 × 1024 + ino × 128
    return (uint32_t)super.inode_offset * (uint32_t)super.sz_blks
         + ino * (uint32_t)sizeof(struct newfs_inode_d);
	// super.inode_offset：inode区域起始块号
	// super.sz_blks：每块1024字节
	// ino：inode 编号
}

static uint32_t newfs_blk_offset(uint32_t blk) {
    return blk * (uint32_t)super.sz_blks;
}

static int newfs_bit_alloc(uint8_t *map, int max_bits) {
    int i;
    for (i = 0; i < max_bits; i++) {
        if ((map[i / 8] & (uint8_t)(1u << (i % 8))) == 0) {
            map[i / 8] |= (uint8_t)(1u << (i % 8));
            return i;
        }
    }
    return -1;// 全部bit都是1，没有空闲，分配失败返回-1
}

static int newfs_alloc_blk(void) {
    int bit = newfs_bit_alloc(super.map_data, super.data_blks);
    char zero[NEWFS_BLK_SZ];

    if (bit < 0) {
        return -1;
    }

    memset(zero, 0, sizeof(zero));
    if (newfs_io_write((int)newfs_blk_offset((uint32_t)(super.data_offset + bit)),
                       zero, sizeof(zero)) != NEWFS_ERROR_NONE) {
        return -1;
    }
    return super.data_offset + bit;
}

static struct newfs_dentry* newfs_new_dentry(const char *name,
                                             newfs_file_type ftype,
                                             uint32_t ino) {
    struct newfs_dentry *dentry = (struct newfs_dentry *)malloc(sizeof(struct newfs_dentry));

    if (dentry == NULL) {
        return NULL;
    }
    memset(dentry, 0, sizeof(struct newfs_dentry));
    strncpy(dentry->name, name, MAX_NAME_LEN - 1);
    dentry->name[MAX_NAME_LEN - 1] = '\0';
    dentry->ftype = ftype;
    dentry->ino   = ino;
    return dentry;
}

/* 只挂链，不计数（装载磁盘数据时用） */
static void newfs_append_dentry(struct newfs_inode *dir, struct newfs_dentry *dentry) {
    struct newfs_dentry *cursor = dir->dentrys;//给子 dentry 记录父目录 dentry（方便路径回溯）

    dentry->parent = dir->dentry;
    if (cursor == NULL) {
        dir->dentrys = dentry;
    }
    else {
        while (cursor->brother != NULL) {
            cursor = cursor->brother;
        }
        cursor->brother = dentry;
    }
}

/* 新建子项时用：尾插并计数 */
static void newfs_link_dentry(struct newfs_inode *dir, struct newfs_dentry *dentry) {
    newfs_append_dentry(dir, dentry);
    dir->dir_cnt++;
}

static struct newfs_inode* newfs_alloc_inode(struct newfs_dentry *dentry) {
    struct newfs_inode *inode;
    int ino = newfs_bit_alloc(super.map_inode, super.inode_max);

    if (ino < 0) {
        return NULL;
    }

    inode = (struct newfs_inode *)malloc(sizeof(struct newfs_inode));
    if (inode == NULL) {
        return NULL;
    }
    memset(inode, 0, sizeof(struct newfs_inode));
    inode->ino   = (uint32_t)ino;
    inode->ftype = dentry->ftype;
    inode->nlink = (dentry->ftype == NEWFS_DIR) ? 2 : 1;
    inode->dentry = dentry;

    dentry->inode = inode;
    dentry->ino   = inode->ino;
    return inode;
}

static struct newfs_inode* newfs_read_inode(struct newfs_dentry *dentry, uint32_t ino) {
    //从磁盘读取磁盘版 inode newfs_inode_d，在内存构建出内存版 newfs_inode
	struct newfs_inode_d inode_d;
    struct newfs_inode  *inode;
    int per_blk = super.sz_blks / (int)sizeof(struct newfs_dentry_d);
    uint32_t i;

    if (newfs_io_read((int)newfs_ino_offset(ino), &inode_d, sizeof(inode_d)) != NEWFS_ERROR_NONE) {
        return NULL;
    }

    inode = (struct newfs_inode *)malloc(sizeof(struct newfs_inode));
    if (inode == NULL) {
        return NULL;
    }
    memset(inode, 0, sizeof(struct newfs_inode));

    inode->ino   = inode_d.ino;
    inode->size  = inode_d.size;
    inode->nlink = inode_d.nlink;
    inode->ftype = (newfs_file_type)inode_d.ftype;
    inode->dir_cnt = 0;
    memcpy(inode->block_pointer, inode_d.block_pointer, sizeof(inode->block_pointer));
    inode->dentry = dentry;
    dentry->ftype = inode->ftype;

    if (inode->ftype == NEWFS_DIR) {
		//如果这个 inode 是目录，还要把目录里面所有存在磁盘上的子 dentry_d 全部读出来、在内存生成 dentry、挂到目录的 brother 链表上
        uint32_t cnt = inode_d.dir_cnt;

        for (i = 0; i < cnt; i++) {
            struct newfs_dentry_d dentry_d;
            struct newfs_dentry  *child;
            uint32_t blk = inode->block_pointer[i / (uint32_t)per_blk];
            int off = (int)newfs_blk_offset(blk) + (int)(i % (uint32_t)per_blk) * (int)sizeof(struct newfs_dentry_d);

            if (blk == 0) {
                break;
            }
            if (newfs_io_read(off, &dentry_d, sizeof(dentry_d)) != NEWFS_ERROR_NONE) {
                return NULL;
            }

            child = newfs_new_dentry(dentry_d.name, (newfs_file_type)dentry_d.ftype, dentry_d.ino);
            if (child == NULL) {
                return NULL;
            }
            newfs_append_dentry(inode, child);
        }
        inode->dir_cnt = cnt;
    }

    return inode;
}

static char* newfs_get_fname(const char *path) {
    const char *p = strrchr(path, '/');//找字符串里最后一个 `/` 的位置
    return (char *)(p == NULL ? path : p + 1);
}

static int newfs_calc_lvl(const char *path) {
	//计算路径层级
    int lvl = 0;
    const char *p = path;

    if (strcmp(path, "/") == 0) {
        return 0;//根目录，层级 0
    }
    while (*p != '\0') {
        if (*p == '/') {
            lvl++;
        }
        p++;
    }
    return lvl;
}

/* 找到返回 1 并回填 dentry；找不到返回 0，dentry 回退到最后一个有效父目录 */
static int newfs_lookup(const char *path, struct newfs_dentry **dentry,
                        int *is_root) {
    struct newfs_dentry *cursor = super.root_dentry;
    struct newfs_dentry *ret    = cursor;
    int   total_lvl = newfs_calc_lvl(path);
    int   lvl = 0;
    int   is_find = 0;
    char *path_cpy;
    char *fname;

    *is_root = 0;
    if (total_lvl == 0) {
        *dentry  = cursor;
        *is_root = 1;
        return 1;
    }

    path_cpy = (char *)malloc(strlen(path) + 1);
    if (path_cpy == NULL) {
        *dentry = NULL;
        return 0;
    }
    strcpy(path_cpy, path);

    fname = strtok(path_cpy, "/");// 使用 / 作为分隔符，取出第一个名字段
    while (fname != NULL) {
        struct newfs_dentry *sub;
        int hit = 0;

        lvl++;

        if (cursor->inode == NULL) {
			// 当前cursor对应的inode还没读到内存，就从磁盘读inode
            cursor->inode = newfs_read_inode(cursor, cursor->ino);
            if (cursor->inode == NULL) {
                break;
            }
        }

        if (cursor->inode->ftype != NEWFS_DIR) {
			// 当前节点不是目录，终止查找
            ret = cursor;
            break;
        }

        sub = cursor->inode->dentrys;
        while (sub != NULL) {
            if (strcmp(sub->name, fname) == 0) {
                hit = 1;
                break;
            }
            sub = sub->brother;
        }
        if (!hit) {
			// hit=0：当前目录下找不到这个名字，查找失败
            ret = cursor;
            break;
        }
        if (lvl == total_lvl) {
            ret = sub;
            is_find = 1;
            if (ret->inode == NULL) {
                ret->inode = newfs_read_inode(ret, ret->ino);
                if (ret->inode == NULL) {
                    is_find = 0;
                }
            }
            break;
        }

		// 不是最后一级：更新cursor，进入这个子目录，继续解析下一段路径
        cursor = sub;
        fname  = strtok(NULL, "/");
    }

    free(path_cpy);
    *dentry = ret;
    return is_find;
}

static int newfs_sync_inode(struct newfs_inode *inode) {
	//把内存里的 inode(以及目录的子条目、递归的子 inode)写回磁盘
    struct newfs_inode_d inode_d;
    int per_blk = super.sz_blks / (int)sizeof(struct newfs_dentry_d);//一个磁盘块能放多少个目录项
    int need = 0;//目录需要占用几个块
    int i;

    if (inode == NULL) {
        return NEWFS_ERROR_NONE;
    }

    if (inode->ftype == NEWFS_DIR) {
        need = ((int)inode->dir_cnt + per_blk - 1) / per_blk;
        if (need > 6) {
            need = 6;
        }
        for (i = 0; i < need; i++) {
            if (inode->block_pointer[i] == 0) {
                int blk = newfs_alloc_blk();
                if (blk < 0) {
                    return -NEWFS_ERROR_NOSPACE;
                }
                inode->block_pointer[i] = (uint32_t)blk;
            }
        }
        inode->size = inode->dir_cnt * (uint32_t)sizeof(struct newfs_dentry_d);
    }

    memset(&inode_d, 0, sizeof(inode_d));
    inode_d.ino   = inode->ino;
    inode_d.size  = inode->size;
    inode_d.nlink = inode->nlink;
    inode_d.ftype = (uint32_t)inode->ftype;
    inode_d.dir_cnt = inode->dir_cnt;
    memcpy(inode_d.block_pointer, inode->block_pointer, sizeof(inode_d.block_pointer));

    if (newfs_io_write((int)newfs_ino_offset(inode->ino), &inode_d, sizeof(inode_d))
        != NEWFS_ERROR_NONE) {
        return -NEWFS_ERROR_IO;
    }

    if (inode->ftype == NEWFS_DIR) {
        struct newfs_dentry *cursor = inode->dentrys;

        for (i = 0; cursor != NULL && i < (int)inode->dir_cnt; i++, cursor = cursor->brother) {
            struct newfs_dentry_d dentry_d;
            uint32_t blk = inode->block_pointer[i / per_blk];
            int off = (int)newfs_blk_offset(blk) + (i % per_blk) * (int)sizeof(struct newfs_dentry_d);

            memset(&dentry_d, 0, sizeof(dentry_d));
            dentry_d.ino   = cursor->ino;
            dentry_d.ftype = (uint32_t)cursor->ftype;
            memcpy(dentry_d.name, cursor->name, MAX_NAME_LEN);

            if (newfs_io_write(off, &dentry_d, sizeof(dentry_d)) != NEWFS_ERROR_NONE) {
                return -NEWFS_ERROR_IO;
            }
        }

        for (cursor = inode->dentrys; cursor != NULL; cursor = cursor->brother) {
            if (cursor->inode != NULL) {
                int ret = newfs_sync_inode(cursor->inode);
                if (ret != NEWFS_ERROR_NONE) {
                    return ret;
                }
            }
        }
    }

    return NEWFS_ERROR_NONE;
}

static int newfs_format(void) {
	//把空白 disk.img 初始化成一个全新的 NEWFS 文件系统
    struct newfs_super_d super_d;//磁盘版超级块
    struct newfs_dentry *root_dentry;//根目录/的内存目录项
    struct newfs_inode  *root_inode;//根目录的内存 inode

    super.magic = NEWFS_MAGIC;
    super.sz_blks = NEWFS_BLK_SZ;

    super.super_offset     = NEWFS_SUPER_OFFSET;
    super.super_blks       = NEWFS_SUPER_BLKS;
    super.inode_map_offset = NEWFS_INODE_MAP_OFFSET;
    super.inode_map_blks   = NEWFS_INODE_MAP_BLKS;
    super.data_map_offset  = NEWFS_DATA_MAP_OFFSET;
    super.data_map_blks    = NEWFS_DATA_MAP_BLKS;
    super.inode_offset     = NEWFS_INODE_OFFSET;
    super.inode_blks       = NEWFS_INODE_BLKS;
    super.data_offset      = NEWFS_DATA_OFFSET;
    super.data_blks        = NEWFS_DATA_BLKS;
    super.inode_max        = NEWFS_INODE_MAX;
    super.root_ino         = NEWFS_ROOT_INO;

    super.map_inode = (uint8_t *)malloc((size_t)super.inode_map_blks * super.sz_blks);
    super.map_data  = (uint8_t *)malloc((size_t)super.data_map_blks * super.sz_blks);
    if (super.map_inode == NULL || super.map_data == NULL) {
        return -NEWFS_ERROR_NOSPACE;
    }
    memset(super.map_inode, 0, (size_t)super.inode_map_blks * super.sz_blks);
    memset(super.map_data,  0, (size_t)super.data_map_blks * super.sz_blks);

    root_dentry = newfs_new_dentry("/", NEWFS_DIR, NEWFS_ROOT_INO);
    if (root_dentry == NULL) {
        return -NEWFS_ERROR_NOSPACE;
    }
    root_inode = newfs_alloc_inode(root_dentry);
    if (root_inode == NULL) {
        return -NEWFS_ERROR_NOSPACE;
    }
    super.root_dentry = root_dentry;

    memset(&super_d, 0, sizeof(super_d));
    super_d.magic          = (uint32_t)super.magic;
    super_d.sz_blks        = (uint32_t)super.sz_blks;
    super_d.blks_nums      = NEWFS_BLKS_TOTAL;
    super_d.super_offset     = (uint32_t)super.super_offset;
    super_d.super_blks       = (uint32_t)super.super_blks;
    super_d.inode_map_offset = (uint32_t)super.inode_map_offset;
    super_d.inode_map_blks   = (uint32_t)super.inode_map_blks;
    super_d.data_map_offset  = (uint32_t)super.data_map_offset;
    super_d.data_map_blks    = (uint32_t)super.data_map_blks;
    super_d.inode_offset     = (uint32_t)super.inode_offset;
    super_d.inode_blks       = (uint32_t)super.inode_blks;
    super_d.data_offset      = (uint32_t)super.data_offset;
    super_d.data_blks        = (uint32_t)super.data_blks;
    super_d.inode_max        = (uint32_t)super.inode_max;
    super_d.root_ino         = (uint32_t)super.root_ino;

    if (newfs_io_write((int)newfs_blk_offset((uint32_t)super.super_offset),
                       &super_d, sizeof(super_d)) != NEWFS_ERROR_NONE) {
        return -NEWFS_ERROR_IO;
    }
    if (newfs_io_write((int)newfs_blk_offset((uint32_t)super.inode_map_offset),
                       super.map_inode, super.inode_map_blks * super.sz_blks) != NEWFS_ERROR_NONE) {
        return -NEWFS_ERROR_IO;
    }
    if (newfs_io_write((int)newfs_blk_offset((uint32_t)super.data_map_offset),
                       super.map_data, super.data_map_blks * super.sz_blks) != NEWFS_ERROR_NONE) {
        return -NEWFS_ERROR_IO;
    }

    /* 根目录为空，不占数据块 */
    return newfs_sync_inode(root_inode);
}

static int newfs_restore(struct newfs_super_d *super_d) {
	//在内存恢复整个 super 结构
    super.magic            = super_d->magic;
    super.sz_blks          = (int)super_d->sz_blks;
    super.super_offset     = (int)super_d->super_offset;
    super.super_blks       = (int)super_d->super_blks;
    super.inode_map_offset = (int)super_d->inode_map_offset;
    super.inode_map_blks   = (int)super_d->inode_map_blks;
    super.data_map_offset  = (int)super_d->data_map_offset;
    super.data_map_blks    = (int)super_d->data_map_blks;
    super.inode_offset     = (int)super_d->inode_offset;
    super.inode_blks       = (int)super_d->inode_blks;
    super.data_offset      = (int)super_d->data_offset;
    super.data_blks        = (int)super_d->data_blks;
    super.inode_max        = (int)super_d->inode_max;
    super.root_ino         = (int)super_d->root_ino;

    super.map_inode = (uint8_t *)malloc((size_t)super.inode_map_blks * super.sz_blks);
    super.map_data  = (uint8_t *)malloc((size_t)super.data_map_blks * super.sz_blks);
    if (super.map_inode == NULL || super.map_data == NULL) {
        return -NEWFS_ERROR_NOSPACE;
    }

    if (newfs_io_read((int)newfs_blk_offset((uint32_t)super.inode_map_offset),
                      super.map_inode, super.inode_map_blks * super.sz_blks) != NEWFS_ERROR_NONE) {
        return -NEWFS_ERROR_IO;
    }
    if (newfs_io_read((int)newfs_blk_offset((uint32_t)super.data_map_offset),
                      super.map_data, super.data_map_blks * super.sz_blks) != NEWFS_ERROR_NONE) {
        return -NEWFS_ERROR_IO;
    }

    super.root_dentry = newfs_new_dentry("/", NEWFS_DIR, (uint32_t)super.root_ino);
    if (super.root_dentry == NULL) {
        return -NEWFS_ERROR_NOSPACE;
    }
    super.root_dentry->inode = newfs_read_inode(super.root_dentry, (uint32_t)super.root_ino);
    if (super.root_dentry->inode == NULL) {
        return -NEWFS_ERROR_IO;
    }

    return NEWFS_ERROR_NONE;
}

void* newfs_init(struct fuse_conn_info * conn_info) {
	/* TODO: 在这里进行挂载 */
	struct newfs_super_d super_d;
    int ret;//保存 format /restore 的返回错误码

    (void)conn_info;//消除 “变量未使用” 编译警告

    super.magic = 0;
    super.root_dentry = NULL;
    super.map_inode = NULL;
    super.map_data = NULL;

    super.fd = ddriver_open((char *)newfs_options.device);
    if (super.fd < 0) {
        fprintf(stderr, "[newfs] open device failed\n");
        fuse_exit(fuse_get_context()->fuse);
        return NULL;
    }

    if (ddriver_ioctl(super.fd, IOC_REQ_DEVICE_SIZE, &super.sz_disk) < 0 ||
        ddriver_ioctl(super.fd, IOC_REQ_DEVICE_IO_SZ, &super.sz_io) < 0) {
        fprintf(stderr, "[newfs] query device failed\n");
        fuse_exit(fuse_get_context()->fuse);
        return NULL;
    }
    super.sz_blks = NEWFS_BLK_SZ;

    if (newfs_io_read(0, &super_d, sizeof(super_d)) != NEWFS_ERROR_NONE) {
        fuse_exit(fuse_get_context()->fuse);
        return NULL;
    }

    if (super_d.magic != NEWFS_MAGIC) {
        ret = newfs_format();
    }
    else {
        ret = newfs_restore(&super_d);
    }

    if (ret != NEWFS_ERROR_NONE) {
        fprintf(stderr, "[newfs] mount failed, ret=%d\n", ret);
        fuse_exit(fuse_get_context()->fuse);
        return NULL;
    }

	return NULL;
}

/**
 * @brief 卸载（umount）文件系统
 *
 * @param p 可忽略
 * @return void
 */
void newfs_destroy(void* p) {
/* TODO: 在这里进行卸载 */

	struct newfs_super_d super_d;

    (void)p;

    if (super.root_dentry == NULL || super.root_dentry->inode == NULL) {
        if (super.fd >= 0) {
            ddriver_close(super.fd);
        }
        return;
    }

    newfs_sync_inode(super.root_dentry->inode);

    memset(&super_d, 0, sizeof(super_d));
    super_d.magic          = (uint32_t)super.magic;
    super_d.sz_blks        = (uint32_t)super.sz_blks;
    super_d.blks_nums      = NEWFS_BLKS_TOTAL;
    super_d.super_offset     = (uint32_t)super.super_offset;
    super_d.super_blks       = (uint32_t)super.super_blks;
    super_d.inode_map_offset = (uint32_t)super.inode_map_offset;
    super_d.inode_map_blks   = (uint32_t)super.inode_map_blks;
    super_d.data_map_offset  = (uint32_t)super.data_map_offset;
    super_d.data_map_blks    = (uint32_t)super.data_map_blks;
    super_d.inode_offset     = (uint32_t)super.inode_offset;
    super_d.inode_blks       = (uint32_t)super.inode_blks;
    super_d.data_offset      = (uint32_t)super.data_offset;
    super_d.data_blks        = (uint32_t)super.data_blks;
    super_d.inode_max        = (uint32_t)super.inode_max;
    super_d.root_ino         = (uint32_t)super.root_ino;

    newfs_io_write((int)newfs_blk_offset((uint32_t)super.super_offset),
                   &super_d, sizeof(super_d));
    newfs_io_write((int)newfs_blk_offset((uint32_t)super.inode_map_offset),
                   super.map_inode, super.inode_map_blks * super.sz_blks);
    newfs_io_write((int)newfs_blk_offset((uint32_t)super.data_map_offset),
                   super.map_data, super.data_map_blks * super.sz_blks);

    free(super.map_inode);
    free(super.map_data);
    super.map_inode = NULL;
    super.map_data  = NULL;

    ddriver_close(super.fd);
}
/**
 * @brief 创建目录
 *
 * @param path 相对于挂载点的路径
 * @param mode 创建模式（只读？只写？），可忽略
 * @return int 0成功，否则返回对应错误号
 */
int newfs_mkdir(const char* path, mode_t mode) {
	/* TODO: 解析路径，创建目录 */
	struct newfs_dentry *parent;
    struct newfs_inode  *inode;
    struct newfs_dentry *dentry;
    int is_root = 0;

    (void)mode;

    if (newfs_lookup(path, &parent, &is_root)) {
        return -NEWFS_ERROR_EXISTS;
    }
	// 校验父目录是否合法
    if (parent == NULL || parent->inode == NULL ||
        parent->inode->ftype != NEWFS_DIR) {
        return -NEWFS_ERROR_NOTDIR;
    }

    dentry = newfs_new_dentry(newfs_get_fname(path), NEWFS_DIR, 0);
    if (dentry == NULL) {
        return -NEWFS_ERROR_NOSPACE;
    }
    inode = newfs_alloc_inode(dentry);
    if (inode == NULL) {
        free(dentry);
        return -NEWFS_ERROR_NOSPACE;
    }

    newfs_link_dentry(parent->inode, dentry);
    return NEWFS_ERROR_NONE;
}

/**
 * @brief 获取文件或目录的属性，该函数非常重要
 *
 * @param path 相对于挂载点的路径
 * @param newfs_stat 返回状态
 * @return int 0成功，否则返回对应错误号
 */
int newfs_getattr(const char* path, struct stat * newfs_stat) {
	/* TODO: 解析路径，获取Inode，填充newfs_stat，可参考/fs/simplefs/sfs.c的sfs_getattr()函数实现 */
	struct newfs_dentry *dentry;
    struct newfs_inode  *inode;
    int is_root = 0;

    if (!newfs_lookup(path, &dentry, &is_root) || dentry == NULL) {
        return -NEWFS_ERROR_NOTFOUND;
    }
    if (dentry->inode == NULL) {
        dentry->inode = newfs_read_inode(dentry, dentry->ino);
        if (dentry->inode == NULL) {
            return -NEWFS_ERROR_NOTFOUND;
        }
    }

    inode = dentry->inode;
    memset(newfs_stat, 0, sizeof(struct stat));
    newfs_stat->st_uid     = getuid();
    newfs_stat->st_gid     = getgid();
    newfs_stat->st_blksize = super.sz_blks;

    if (inode->ftype == NEWFS_DIR) {
        newfs_stat->st_mode  = S_IFDIR | NEWFS_DEFAULT_PERM;
        newfs_stat->st_nlink = 2;
        newfs_stat->st_size  = (off_t)inode->dir_cnt * (off_t)sizeof(struct newfs_dentry_d);
    }
    else {
        newfs_stat->st_mode  = S_IFREG | NEWFS_DEFAULT_PERM;
        newfs_stat->st_nlink = 1;
        newfs_stat->st_size  = (off_t)inode->size;
    }

    newfs_stat->st_blocks = (newfs_stat->st_size + 511) / 512;
    if (is_root) {
        newfs_stat->st_nlink = 2;
    }

    return NEWFS_ERROR_NONE;
}

/**
 * @brief 遍历目录项，填充至buf，并交给FUSE输出
 *
 * @param path 相对于挂载点的路径
 * @param buf 输出buffer
 * @param filler 参数讲解:
 *
 * typedef int (*fuse_fill_dir_t) (void *buf, const char *name,
 *				const struct stat *stbuf, off_t off)
 * buf: name会被复制到buf中
 * name: dentry名字
 * stbuf: 文件状态，可忽略
 * off: 下一次offset从哪里开始，这里可以理解为第几个dentry
 *
 * @param offset 第几个目录项？
 * @param fi 可忽略
 * @return int 0成功，否则返回对应错误号
 */
int newfs_readdir(const char * path, void * buf, fuse_fill_dir_t filler, off_t offset,
			    		 struct fuse_file_info * fi) {
    /* TODO: 解析路径，获取目录的Inode，并读取目录项，利用filler填充到buf，可参考/fs/simplefs/sfs.c的sfs_readdir()函数实现 */
    struct newfs_dentry *dentry;
    struct newfs_dentry *cursor;
    struct newfs_inode  *inode;
    int is_root = 0;

    (void)offset;
    (void)fi;

    if (!newfs_lookup(path, &dentry, &is_root) || dentry == NULL) {
        return -NEWFS_ERROR_NOTFOUND;
    }
    if (dentry->inode == NULL) {
        dentry->inode = newfs_read_inode(dentry, dentry->ino);
        if (dentry->inode == NULL) {
            return -NEWFS_ERROR_NOTFOUND;
        }
    }

    inode = dentry->inode;
    if (inode->ftype != NEWFS_DIR) {
        return -NEWFS_ERROR_NOTDIR;
    }

    cursor = inode->dentrys;
    while (cursor != NULL) {
        if (filler(buf, cursor->name, NULL, 0) != 0) {
            break;
        }
        cursor = cursor->brother;
    }

    return NEWFS_ERROR_NONE;
}

/**
 * @brief 创建文件
 *
 * @param path 相对于挂载点的路径
 * @param mode 创建文件的模式，可忽略
 * @param dev 设备类型，可忽略
 * @return int 0成功，否则返回对应错误号
 */
int newfs_mknod(const char* path, mode_t mode, dev_t dev) {
	/* TODO: 解析路径，并创建相应的文件 */
	struct newfs_dentry *parent;
    struct newfs_inode  *inode;
    struct newfs_dentry *dentry;
    int is_root = 0;

    (void)mode;
    (void)dev;

	// 调用lookup查找路径；返回1代表该路径已经存在，不能重复创建
    if (newfs_lookup(path, &parent, &is_root)) {
        return -NEWFS_ERROR_EXISTS;
    }
	// 校验父目录合法性
    if (parent == NULL || parent->inode == NULL ||
        parent->inode->ftype != NEWFS_DIR) {
        return -NEWFS_ERROR_NOTDIR;
    }

    dentry = newfs_new_dentry(newfs_get_fname(path), NEWFS_REG_FILE, 0);
    if (dentry == NULL) {
        return -NEWFS_ERROR_NOSPACE;
    }
    inode = newfs_alloc_inode(dentry);
    if (inode == NULL) {
        free(dentry);
        return -NEWFS_ERROR_NOSPACE;
    }

    //空文件不分配数据块
    inode->size = 0;
    memset(inode->block_pointer, 0, sizeof(inode->block_pointer));

    newfs_link_dentry(parent->inode, dentry);
    return NEWFS_ERROR_NONE;
}

/**
 * @brief 修改时间，为了不让touch报错
 *
 * @param path 相对于挂载点的路径
 * @param tv 实践
 * @return int 0成功，否则返回对应错误号
 */
int newfs_utimens(const char* path, const struct timespec tv[2]) {
	(void)path;
    (void)tv;
    return NEWFS_ERROR_NONE;
}
/******************************************************************************
* SECTION: 选做函数实现
*******************************************************************************/
/**
 * @brief 写入文件
 *
 * @param path 相对于挂载点的路径
 * @param buf 写入的内容
 * @param size 写入的字节数
 * @param offset 相对文件的偏移
 * @param fi 可忽略
 * @return int 写入大小
 */
int newfs_write(const char* path, const char* buf, size_t size, off_t offset,
		        struct fuse_file_info* fi) {
	/* 选做 */
	return size;
}

/**
 * @brief 读取文件
 *
 * @param path 相对于挂载点的路径
 * @param buf 读取的内容
 * @param size 读取的字节数
 * @param offset 相对文件的偏移
 * @param fi 可忽略
 * @return int 读取大小
 */
int newfs_read(const char* path, char* buf, size_t size, off_t offset,
		       struct fuse_file_info* fi) {
	/* 附加题一：完成普通文件读取，供 FUSE 和附加题复用。 */
	return -ENOSYS;
}

/**
 * @brief 删除文件
 *
 * @param path 相对于挂载点的路径
 * @return int 0成功，否则返回对应错误号
 */
int newfs_unlink(const char* path) {
	/* 选做 */
	return 0;
}

/**
 * @brief 删除目录
 *
 * 一个可能的删除目录操作如下：
 * rm ./tests/mnt/j/ -r
 *  1) Step 1. rm ./tests/mnt/j/j
 *  2) Step 2. rm ./tests/mnt/j
 * 即，先删除最深层的文件，再删除目录文件本身
 *
 * @param path 相对于挂载点的路径
 * @return int 0成功，否则返回对应错误号
 */
int newfs_rmdir(const char* path) {
	/* 选做 */
	return 0;
}

/**
 * @brief 重命名文件
 *
 * @param from 源文件路径
 * @param to 目标文件路径
 * @return int 0成功，否则返回对应错误号
 */
int newfs_rename(const char* from, const char* to) {
	/* 选做 */
	return 0;
}

/**
 * @brief 打开文件，可以在这里维护fi的信息，例如，fi->fh可以理解为一个64位指针，可以把自己想保存的数据结构
 * 保存在fh中
 *
 * @param path 相对于挂载点的路径
 * @param fi 文件信息
 * @return int 0成功，否则返回对应错误号
 */
int newfs_open(const char* path, struct fuse_file_info* fi) {
	/* 选做 */
	return 0;
}

/**
 * @brief 打开目录文件
 *
 * @param path 相对于挂载点的路径
 * @param fi 文件信息
 * @return int 0成功，否则返回对应错误号
 */
int newfs_opendir(const char* path, struct fuse_file_info* fi) {
	/* 选做 */
	return 0;
}

/**
 * @brief 改变文件大小
 *
 * @param path 相对于挂载点的路径
 * @param offset 改变后文件大小
 * @return int 0成功，否则返回对应错误号
 */
int newfs_truncate(const char* path, off_t offset) {
	/* 选做 */
	return 0;
}


/**
 * @brief 访问文件，因为读写文件时需要查看权限
 *
 * @param path 相对于挂载点的路径
 * @param type 访问类别
 * R_OK: Test for read permission.
 * W_OK: Test for write permission.
 * X_OK: Test for execute permission.
 * F_OK: Test for existence.
 *
 * @return int 0成功，否则返回对应错误号
 */
int newfs_access(const char* path, int type) {
	/* 选做: 解析路径，判断是否存在 */
	return 0;
}


/******************************************************************************
* SECTION: FUSE入口
*******************************************************************************/
int main(int argc, char **argv)
{
    int ret;
	struct fuse_args args = FUSE_ARGS_INIT(argc, argv);

	newfs_options.device = strdup("TODO: 这里填写你的ddriver设备路径");

	if (fuse_opt_parse(&args, &newfs_options, option_spec, NULL) == -1)
		return -1;

	/* 教师已接好附加题分发；普通路径仍调用上面的学生回调。 */
	ret = bonus_register(&operations);
	if (ret < 0) {
		fprintf(stderr, "Cannot register bonus callbacks: %s\n", strerror(-ret));
		fuse_opt_free_args(&args);
		return 1;
	}

	ret = fuse_main(args.argc, args.argv, &operations, NULL);
	fuse_opt_free_args(&args);
	return ret;
}