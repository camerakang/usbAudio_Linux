/*
 * USB音频设备实时录音和播放程序（优化版）
 * 使用ALSA库和多线程实现低延迟音频传输
 */

#include <iostream>
#include <alsa/asoundlib.h>
#include <thread>
#include <atomic>
#include <vector>
#include <cstring>
#include <signal.h>
#include <mutex>
#include <condition_variable>
#include <chrono>
#include <cmath>

// 音频参数
const unsigned int CAPTURE_SAMPLE_RATE = 16000;   // 录音采样率
const unsigned int PLAYBACK_SAMPLE_RATE = 48000;  // 播放采样率
const unsigned int CAPTURE_CHANNELS = 1;          // 录音通道数（单声道）
const unsigned int PLAYBACK_CHANNELS = 2;         // 播放通道数（立体声）
const snd_pcm_format_t FORMAT = SND_PCM_FORMAT_S16_LE;  // 16位小端格式
const unsigned int PERIOD_SIZE = 160;             // 周期大小（10ms @ 16kHz）
const unsigned int RING_BUFFER_SIZE = 16000;      // 环形缓冲区大小（1秒）

// 全局标志
std::atomic<bool> running(true);
std::atomic<int> audio_volume(0);  // 音量监控

// 简单的环形缓冲区
class SimpleRingBuffer {
private:
    std::vector<short> buffer;
    std::atomic<size_t> write_pos;
    std::atomic<size_t> read_pos;
    const size_t mask;
    
public:
    SimpleRingBuffer(size_t size) 
        : buffer(size), write_pos(0), read_pos(0), mask(size - 1) {
        // 确保size是2的幂
        if ((size & (size - 1)) != 0) {
            throw std::runtime_error("Buffer size must be power of 2");
        }
    }
    
    bool write(const short* data, size_t count) {
        size_t current_write = write_pos.load();
        size_t current_read = read_pos.load();
        
        // 检查空间
        size_t space = (current_read + buffer.size() - current_write - 1) & mask;
        if (space < count) {
            return false;  // 缓冲区满
        }
        
        // 写入数据
        for (size_t i = 0; i < count; i++) {
            buffer[(current_write + i) & mask] = data[i];
        }
        
        write_pos.store((current_write + count) & mask);
        return true;
    }
    
    bool read(short* data, size_t count) {
        size_t current_write = write_pos.load();
        size_t current_read = read_pos.load();
        
        // 检查可用数据
        size_t available = (current_write + buffer.size() - current_read) & mask;
        if (available < count) {
            return false;  // 数据不足
        }
        
        // 读取数据
        for (size_t i = 0; i < count; i++) {
            data[i] = buffer[(current_read + i) & mask];
        }
        
        read_pos.store((current_read + count) & mask);
        return true;
    }
    
    size_t available() const {
        size_t current_write = write_pos.load();
        size_t current_read = read_pos.load();
        return (current_write + buffer.size() - current_read) & mask;
    }
};

// 信号处理
void signal_handler(int sig) {
    if (sig == SIGINT || sig == SIGTERM) {
        std::cout << "\n正在停止..." << std::endl;
        running = false;
    }
}

// ALSA设备类
class AlsaDevice {
private:
    snd_pcm_t* handle;
    std::string device_name;
    snd_pcm_stream_t stream;
    unsigned int rate;
    unsigned int channels;
    snd_pcm_uframes_t period_size;
    
public:
    AlsaDevice(const std::string& name, snd_pcm_stream_t s, 
               unsigned int r, unsigned int ch, snd_pcm_uframes_t ps)
        : handle(nullptr), device_name(name), stream(s), 
          rate(r), channels(ch), period_size(ps) {}
    
    ~AlsaDevice() {
        close();
    }
    
    bool open() {
        int err = snd_pcm_open(&handle, device_name.c_str(), stream, 0);
        if (err < 0) {
            std::cerr << "无法打开设备 " << device_name 
                      << ": " << snd_strerror(err) << std::endl;
            return false;
        }
        
        // 配置硬件参数
        snd_pcm_hw_params_t* hw_params;
        snd_pcm_hw_params_alloca(&hw_params);
        
        err = snd_pcm_hw_params_any(handle, hw_params);
        if (err < 0) {
            std::cerr << "无法初始化硬件参数: " << snd_strerror(err) << std::endl;
            return false;
        }
        
        // 设置访问类型
        err = snd_pcm_hw_params_set_access(handle, hw_params, SND_PCM_ACCESS_RW_INTERLEAVED);
        if (err < 0) {
            std::cerr << "无法设置访问类型: " << snd_strerror(err) << std::endl;
            return false;
        }
        
        // 设置格式
        err = snd_pcm_hw_params_set_format(handle, hw_params, FORMAT);
        if (err < 0) {
            std::cerr << "无法设置格式: " << snd_strerror(err) << std::endl;
            return false;
        }
        
        // 设置通道数
        err = snd_pcm_hw_params_set_channels(handle, hw_params, channels);
        if (err < 0) {
            std::cerr << "无法设置通道数: " << snd_strerror(err) << std::endl;
            return false;
        }
        
        // 设置采样率
        unsigned int actual_rate = rate;
        err = snd_pcm_hw_params_set_rate_near(handle, hw_params, &actual_rate, 0);
        if (err < 0) {
            std::cerr << "无法设置采样率: " << snd_strerror(err) << std::endl;
            return false;
        }
        
        // 设置周期大小
        snd_pcm_uframes_t actual_period = period_size;
        err = snd_pcm_hw_params_set_period_size_near(handle, hw_params, &actual_period, 0);
        if (err < 0) {
            std::cerr << "无法设置周期大小: " << snd_strerror(err) << std::endl;
        }
        
        // 设置缓冲区大小（4个周期）
        snd_pcm_uframes_t buffer_size = period_size * 4;
        err = snd_pcm_hw_params_set_buffer_size_near(handle, hw_params, &buffer_size);
        if (err < 0) {
            std::cerr << "无法设置缓冲区大小: " << snd_strerror(err) << std::endl;
        }
        
        // 应用参数
        err = snd_pcm_hw_params(handle, hw_params);
        if (err < 0) {
            std::cerr << "无法设置硬件参数: " << snd_strerror(err) << std::endl;
            return false;
        }
        
        // 准备设备
        err = snd_pcm_prepare(handle);
        if (err < 0) {
            std::cerr << "无法准备设备: " << snd_strerror(err) << std::endl;
            return false;
        }
        
        return true;
    }
    
    snd_pcm_sframes_t read(short* buffer, snd_pcm_uframes_t frames) {
        return snd_pcm_readi(handle, buffer, frames);
    }
    
    snd_pcm_sframes_t write(const short* buffer, snd_pcm_uframes_t frames) {
        return snd_pcm_writei(handle, buffer, frames);
    }
    
    void recover(int err) {
        if (err == -EPIPE) {
            snd_pcm_prepare(handle);
        } else if (err == -ESTRPIPE) {
            while ((err = snd_pcm_resume(handle)) == -EAGAIN) {
                usleep(100000);
            }
            if (err < 0) {
                snd_pcm_prepare(handle);
            }
        }
    }
    
    void close() {
        if (handle) {
            snd_pcm_drop(handle);
            snd_pcm_close(handle);
            handle = nullptr;
        }
    }
};

// 录音线程
void capture_thread(AlsaDevice& device, SimpleRingBuffer& buffer) {
    std::vector<short> local_buffer(PERIOD_SIZE);
    int error_count = 0;
    
    std::cout << "录音线程启动" << std::endl;
    
    while (running) {
        snd_pcm_sframes_t frames = device.read(local_buffer.data(), PERIOD_SIZE);
        
        if (frames < 0) {
            device.recover(frames);
            error_count++;
            if (error_count > 10) {
                std::cerr << "录音错误过多，退出" << std::endl;
                break;
            }
            continue;
        }
        
        if (frames > 0) {
            error_count = 0;
            
            // 计算音量
            long sum = 0;
            for (int i = 0; i < frames; i++) {
                sum += std::abs(local_buffer[i]);
            }
            audio_volume = sum / frames;
            
            // 写入环形缓冲区
            if (!buffer.write(local_buffer.data(), frames)) {
                // 缓冲区满，丢弃数据
                static int overflow_count = 0;
                if (++overflow_count % 100 == 0) {
                    std::cerr << "录音缓冲区溢出" << std::endl;
                }
            }
        }
    }
    
    std::cout << "录音线程结束" << std::endl;
}

// 播放线程
void playback_thread(AlsaDevice& device, SimpleRingBuffer& buffer) {
    std::vector<short> mono_buffer(PERIOD_SIZE);
    std::vector<short> stereo_buffer(PERIOD_SIZE * 3 * 2);  // 3倍上采样，立体声
    int silence_count = 0;
    
    std::cout << "播放线程启动" << std::endl;
    
    while (running) {
        // 从环形缓冲区读取
        if (!buffer.read(mono_buffer.data(), PERIOD_SIZE)) {
            // 没有数据，播放静音
            std::fill(stereo_buffer.begin(), stereo_buffer.end(), 0);
            silence_count++;
            if (silence_count > 100) {
                usleep(10000);  // 10ms
                continue;
            }
        } else {
            silence_count = 0;
            
            // 简单的3倍上采样（16kHz -> 48kHz）
            for (size_t i = 0; i < PERIOD_SIZE; i++) {
                short sample = mono_buffer[i];
                // 每个输入样本生成3个输出样本（简单复制）
                for (int j = 0; j < 3; j++) {
                    size_t idx = (i * 3 + j) * 2;
                    stereo_buffer[idx] = sample;      // 左声道
                    stereo_buffer[idx + 1] = sample;  // 右声道
                }
            }
        }
        
        // 播放
        size_t frames_to_play = PERIOD_SIZE * 3;
        size_t frames_played = 0;
        
        while (frames_played < frames_to_play && running) {
            snd_pcm_sframes_t frames = device.write(
                &stereo_buffer[frames_played * 2],
                frames_to_play - frames_played
            );
            
            if (frames < 0) {
                device.recover(frames);
                break;
            } else {
                frames_played += frames;
            }
        }
    }
    
    std::cout << "播放线程结束" << std::endl;
}

// 监控线程
void monitor_thread(SimpleRingBuffer& buffer) {
    while (running) {
        std::this_thread::sleep_for(std::chrono::seconds(1));
        
        size_t available = buffer.available();
        int volume = audio_volume.load();
        
        std::cout << "\r缓冲区: " << available << "/" << RING_BUFFER_SIZE 
                  << " 样本, 音量: " << volume << "    " << std::flush;
    }
}

int main(int argc, char* argv[]) {
    // 信号处理
    signal(SIGINT, signal_handler);
    signal(SIGTERM, signal_handler);
    
    // 设备名称
    std::string capture_device = "hw:2,0";
    std::string playback_device = "hw:2,0";
    
    if (argc > 1) {
        capture_device = argv[1];
        if (argc > 2) {
            playback_device = argv[2];
        } else {
            playback_device = argv[1];
        }
    }
    
    std::cout << "USB音频实时传输程序" << std::endl;
    std::cout << "录音: " << capture_device << " (" << CAPTURE_SAMPLE_RATE 
              << "Hz, " << CAPTURE_CHANNELS << "ch)" << std::endl;
    std::cout << "播放: " << playback_device << " (" << PLAYBACK_SAMPLE_RATE 
              << "Hz, " << PLAYBACK_CHANNELS << "ch)" << std::endl;
    std::cout << "按 Ctrl+C 停止\n" << std::endl;
    
    // 创建设备
    AlsaDevice capture(capture_device, SND_PCM_STREAM_CAPTURE,
                      CAPTURE_SAMPLE_RATE, CAPTURE_CHANNELS, PERIOD_SIZE);
    AlsaDevice playback(playback_device, SND_PCM_STREAM_PLAYBACK,
                       PLAYBACK_SAMPLE_RATE, PLAYBACK_CHANNELS, PERIOD_SIZE * 3);
    
    // 打开设备
    if (!capture.open() || !playback.open()) {
        return 1;
    }
    
    // 创建环形缓冲区
    SimpleRingBuffer ring_buffer(16384);  // 必须是2的幂
    
    // 启动线程
    std::thread capture_thr(capture_thread, std::ref(capture), std::ref(ring_buffer));
    std::thread playback_thr(playback_thread, std::ref(playback), std::ref(ring_buffer));
    std::thread monitor_thr(monitor_thread, std::ref(ring_buffer));
    
    // 等待线程结束
    capture_thr.join();
    playback_thr.join();
    running = false;
    monitor_thr.join();
    
    std::cout << "\n程序结束" << std::endl;
    
    return 0;
}
