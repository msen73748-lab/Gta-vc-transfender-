LOCAL_PATH := $(call my-dir)
include $(CLEAR_VARS)
LOCAL_MODULE := VCTranfender
LOCAL_SRC_FILES := main.cpp $(patsubst $(LOCAL_PATH)/%,%,$(wildcard $(LOCAL_PATH)/mod/logger.cpp $(LOCAL_PATH)/mod/interface.cpp))
LOCAL_C_INCLUDES := $(LOCAL_PATH)
LOCAL_CPPFLAGS := -std=c++17 -O2 -mfloat-abi=softfp
LOCAL_LDLIBS := -llog
include $(BUILD_SHARED_LIBRARY)
