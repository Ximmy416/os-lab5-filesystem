# Lab5 基于 FUSE 的 EXT2 风格文件系统

操作系统课程实验五。在 Linux 用户态用 FUSE 实现一个青春版 EXT2 文件系统，通过 libddriver 访问一块 4 MB 虚拟磁盘。

## 目录结构

```
fs/demo    任务一：ddriver 与 FUSE 的最小闭环（init / destroy / getattr / readdir）
fs/newfs   任务二：完整文件系统（超级块、位图、inode、目录项、持久化）
```

## 实验环境

- WSL2 + Ubuntu 24.04
- FUSE 2.9.x（`libfuse-dev`）
- CMake 3.16+、gcc
- libddriver（`~/lib/libddriver.a`）与 ddriver 守护进程（`~/ddriver`，4 MB 镜像）

## 构建

```bash
cd fs/newfs
cmake -B build
cmake --build build -j
```

任务一同理，在 `fs/demo` 下执行相同命令。

## 运行

先确保 ddriver 已启动，然后挂载：

```bash
./build/newfs --device=$HOME/ddriver ./tests/mnt
```

不加 `-f` 时 libfuse 会 daemon 化，提示符立即返回但挂载已经成功。用下面的命令确认：

```bash
mount | grep newfs
```

卸载时不要站在挂载点内部，否则相对路径会被解析成 `mnt/tests/mnt`：

```bash
cd ..
fusermount -u ./tests/mnt
```

## 测试

```bash
bash tests/test.sh
```

按提示输入 `N` 运行基础功能测试，覆盖 mount、mkdir、touch、ls、remount 五组用例。

## 磁盘布局

```
| BSIZE = 1024 B |
| Super(1) | Inode Map(1) | DATA Map(1) | INODE(73) | DATA(4020) |
```

- 全盘 4096 个 1024 B 块，共 4 MB
- inode 128 B，73 块共 584 个
- 目录项 136 B，每块 7 项，单目录最多 42 项
- 单文件 6 个直接块，最大 6 KiB

## 已实现

- `init` / `destroy`：按 magic 判断格式化或恢复，卸载时递归写回目录树、inode 与位图
- `mkdir` / `mknod`：创建目录与普通文件，空文件不预分配数据块
- `getattr` / `readdir` / `utimens`：属性填充、目录遍历、忽略时间戳
- 512 B 对齐的读-改-写 IO 封装、inode 与数据块位图分配、逐级路径解析

## 未实现

- 文件内容读写：`read` 返回 `-ENOSYS`，`write` 未注册
- `unlink` / `rmdir` / `rename` / `truncate`：保留空实现
- 附加题 checkpoint 与 vector

## 说明

提交内容不包含 `build/`、虚拟磁盘文件与训练数据。基础功能测评得分 30/30。
