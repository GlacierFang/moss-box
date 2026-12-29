# moss-box 固件 —— ESP32-C3 气象景盒
#
# 0.2.0 起整体迁到 ESP-IDF：
#   之前用 Arduino 框架写配网，坑全在 Arduino 的 Wi-Fi 封装层
#   （disconnect(true)=拆掉 STA 接口、available()=「有字节可读」不是「在线」…），
#   加上 platformio.ini 里 platform 没锁版本，CI 随时可能换 core/IDF。
#   现在改成和 ai-agent-pet 同构的纯 IDF 工程：只有一套 Wi-Fi 语义，版本钉死。
#
# 构建产物：build/merged-binary.bin（整片镜像，烧 0x0）
cmake_minimum_required(VERSION 3.16)

include($ENV{IDF_PATH}/tools/cmake/project.cmake)
project(mossbox)
