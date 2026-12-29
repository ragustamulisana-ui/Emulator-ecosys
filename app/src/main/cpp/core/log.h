#pragma once

#include <android/log.h>

#ifndef MYENGINE_LOG_TAG
#define MYENGINE_LOG_TAG "MyRomEngine"
#endif

#define LOGI(...) __android_log_print(ANDROID_LOG_INFO,  MYENGINE_LOG_TAG, __VA_ARGS__)
#define LOGW(...) __android_log_print(ANDROID_LOG_WARN,  MYENGINE_LOG_TAG, __VA_ARGS__)
#define LOGE(...) __android_log_print(ANDROID_LOG_ERROR, MYENGINE_LOG_TAG, __VA_ARGS__)

#ifdef NDEBUG
#define LOGD(...) ((void)0)
#else
#define LOGD(...) __android_log_print(ANDROID_LOG_DEBUG, MYENGINE_LOG_TAG, __VA_ARGS__)
#endif
