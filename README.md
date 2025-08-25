# USB音频设备测试程序

这是一个使用ALSA库实现的USB音频设备实时录音和播放测试程序。

## 功能特点

- 实时音频录制和播放
- 支持USB音频设备
- 可配置的音频参数
- 错误恢复机制
- 信号处理（Ctrl+C 优雅退出）

## 编译

```bash
make
```

## 运行

### 使用默认USB音频设备（hw:2,0）
```bash
./audio_test
```

### 指定音频设备
```bash
# 使用相同设备进行录音和播放
./audio_test hw:2,0

# 使用不同设备进行录音和播放
./audio_test hw:2,0 hw:1,0
```

## 音频参数

- 采样率: 44100 Hz
- 通道数: 2（立体声）
- 采样格式: 16位小端格式
- 缓冲区大小: 1024帧

## 注意事项

1. 运行程序前请确保USB音频设备已正确连接
2. 使用 `arecord -l` 和 `aplay -l` 命令查看可用的音频设备
3. 程序运行时会实时将麦克风的输入传输到扬声器，请注意音量设置以避免啸叫
4. 按 Ctrl+C 可以优雅地停止程序

## 故障排除

如果遇到问题，可以尝试：

1. 检查设备权限：
```bash
sudo usermod -a -G audio $USER
```

2. 调整音量：
```bash
alsamixer -c 2  # 2是USB音频设备的卡号
```

3. 测试设备：
```bash
# 录音测试
arecord -D hw:2,0 -f S16_LE -r 44100 -c 2 test.wav

# 播放测试
aplay -D hw:2,0 test.wav

# 查看当前音量
amixer -c 2 sget PCM

# 设置音量为50%
amixer -c 2 sset PCM 50%

# 设置音量为最大
amixer -c 2 sset PCM 100%

# 静音/取消静音
amixer -c 2 sset PCM mute
amixer -c 2 sset PCM unmute
```
