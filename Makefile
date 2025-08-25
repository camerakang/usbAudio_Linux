# USB音频测试程序简化Makefile

# 编译器和选项
CXX = g++
CXXFLAGS = -Wall -O2 -std=c++11 -pthread
LDFLAGS = -lasound -pthread

# 目标和源文件
TARGET = audio_realtime
SOURCE = audio_realtime.cpp

# 默认目标
all: $(TARGET)

# 编译规则
$(TARGET): $(SOURCE)
	$(CXX) $(CXXFLAGS) $(SOURCE) -o $(TARGET) $(LDFLAGS)

# 运行程序
run: $(TARGET)
	./$(TARGET)

# 清理
clean:
	rm -f $(TARGET)

# 帮助
help:
	@echo "使用方法:"
	@echo "  make       - 编译程序"
	@echo "  make run   - 编译并运行程序"
	@echo "  make clean - 清理编译文件"
	@echo "  make help  - 显示帮助"

.PHONY: all run clean help