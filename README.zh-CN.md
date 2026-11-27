# 无线 CarPlay 安卓桥接

[English](README.md)

PlayBridge 是一款实验性的 Android 应用。它通过兼容的无线 CarPlay 接收端转发手机车联应用的画面和声音，并将触摸操作回传到手机。需要搭载 arm64 处理器、运行 Android 12 或更新版本的手机。应用包名为 `com.playbridge.app`。

应用支持简体中文和英文，默认跟随系统语言。Android 13 及更新版本可以在系统设置中单独选择应用语言。

应用会按以下顺序选择第一个可用的车联来源。

1. [Android Auto](docs/ANDROID_AUTO.md)，需要启动车机服务器
2. 兼容的小米 CarWith
3. [OPPO Car+](docs/CARPLUS.md)
4. [受支持的本机 CarLife 应用](docs/LOCAL_CARLIFE.md)

Android Auto 的画面、音乐和触摸回传已在 Pixel 6a 和 Windows 接收端上验证。OPPO Car+ 和本机 CarLife 已有协议测试覆盖，相关品牌手机和实体车机的兼容性仍待验证。

## 构建与测试

安装 Python 3.10+、JDK 17+、xmake 3.1+、Android SDK API 35 和 NDK r27，然后在仓库根目录运行以下命令。

```text
python build.py --configuration debug --sdk <SDK> --ndk <NDK-r27> --java-home <JDK>
python test.py --sdk <SDK> --java-home <JDK>
```

调试 APK 输出到 `artifacts/`。构建环境、发布签名和测试方法见[开发指南](docs/DEVELOPMENT.md)，二进制发布要求见[分发指南](docs/DISTRIBUTION.md)。

## 目录结构

| 路径 | 内容 |
| --- | --- |
| `app/` | Android 界面、前台服务、设备发现、JNI 桥接与 Java 测试 |
| `native/` | C++20 协议、加密、网络、媒体处理与原生测试 |
| `tools/` | Python 构建辅助脚本和 APK 打包工具 |
| `docs/` | 构建、使用和分发文档 |
| `licenses/` | 第三方许可证与署名 |

## 许可证

Android 项目采用 [GPLv3](LICENSE)。Android Auto 实现包含一个依据 AGPL-3.0-or-later 分发的上游公开测试材料。GPLv3 继续适用于 GPL 覆盖的部分，AGPLv3 第 13 条适用于组合后的作品。详见[第三方声明](licenses/THIRD_PARTY_NOTICES.md)。

CarPlay 和 Android Auto 是各自所有者的商标。此应用是独立项目，请在停车时设置和测试。
