# Switch URL Player

一个带「网址前缀」功能的 Switch 自制视频播放器。核心解决一个问题：**Switch 自带软键盘打一长串网址太痛苦**。

做法：在设置里存一个固定前缀，每次只看视频时只输入短后缀，程序自动拼成完整 URL 播放。

```
前缀:  http://192.168.1.100/Media/
后缀:  电影01.mp4
实际:  http://192.168.1.100/Media/电影01.mp4  ->  播放
```

技术栈：libnx + FFmpeg 7.1（硬解 H.264/HEVC/VP9/AV1）。

---

## 一、云端编译（本机不用装任何东西）

本机没有 devkitPro 也能编译，用 GitHub Actions。

1. 在 GitHub 新建一个仓库（比如 `switch-url-player`）。
2. 把本目录**所有文件**上传进去（包括 `.github/workflows/build.yml`、`source/main.c`、`Makefile`、`icon.jpg`、`README.md`）。
   - 注意 `.github` 是隐藏文件夹，拖拽时别漏掉；也可以用 `git add -A` 全部提交。
3. 上传后 GitHub 会自动触发 Actions 里的 `Build URL Player NRO`。
   - 没自动触发就进 `Actions` 标签页，点 `Run workflow` 手动跑一次。
4. 编译完成后，在本次运行的页面下方 `Artifacts` 里下载 `urlplayer-nro`（是个 zip）。
5. 解压得到 `urlplayer.nro`，这就是成品。

> 想重新编译：改完代码 `git commit && git push`，Actions 会再跑一次。

## 二、安装到 Switch

1. 在 SD 卡建目录 `switch/urlplayer/`。
2. 把 `urlplayer.nro` 放进去：`SD:/switch/urlplayer/urlplayer.nro`。
3. 进 Atmosphère 的相册（hbmenu），选 `urlplayer` 按 A 运行。
   - 建议用「按住 R 启动游戏」的方式进入 hbmenu，释放全部内存，播放更稳。

## 三、使用

### 主菜单

| 按键 | 功能 |
|---|---|
| A | 播放：输入后缀，自动拼前缀后播放 |
| X | 编辑 URL 前缀（存到 SD 卡，下次还在） |
| Y | 把前缀恢复默认值 |
| + | 退出 |

### 第一次用：设置前缀

进程序按 **X**，用软键盘输入你的视频地址前缀，例如：

```
http://192.168.1.100/Media/
```

或者网盘/网站给的地址前缀。输完自动保存到 `SD:/switch/urlplayer/config.txt`。

### 以后看视频

按 **A**，只输入短后缀，例如：

```
电影01.mp4
```

程序拼成 `http://192.168.1.100/Media/电影01.mp4` 并播放。**再也不用每次敲长网址。**

### 播放中按键

| 按键 | 功能 |
|---|---|
| A | 暂停 / 继续 |
| B 或 + | 停止，返回菜单 |
| L / R | 快退 / 快进（预留） |
| 上下 | 音量（预留） |

## 四、前缀写法示例

| 场景 | 前缀 | 后缀 | 拼出来 |
|---|---|---|---|
| 局域网 NAS | `http://192.168.1.100/视频/` | `电影01.mp4` | `http://192.168.1.100/视频/电影01.mp4` |
| 网站目录 | `https://example.com/v/` | `ep01.mkv` | `https://example.com/v/ep01.mkv` |
| 直接用完整链接 | 前缀留空 `/` | 完整 URL | 直接播完整链接 |

> 前缀以 `/` 结尾最省事。程序会自动处理前缀末尾和后缀开头之间的斜杠。

## 五、限制与说明

- 链接必须是**文件本身**的直链，支持 Range 请求。需要登录、防盗链 Referer、签名过期的链接（很多网盘/视频站）会失败——这是链接本身不给匿名直连，不是播放器的问题。
- 这是源码工程，没有在本机实机编译验证（本机无 devkitPro）。代码按 libnx / FFmpeg 7.1 API 写，Actions 云端编译。
- 音频目前用简单的阻塞式输出，高码率视频可能轻微卡顿；后续可改成双缓冲/独立线程。
- L/R 快进、音量键是接口预留，尚未实现具体逻辑。

## 六、文件结构

```
switch-url-player/
├── .github/workflows/build.yml   # 云端编译配置
├── source/main.c                 # 播放器全部源码
├── Makefile                      # 编译脚本
├── icon.jpg                      # 程序图标 256x256
└── README.md                     # 本文档
```
