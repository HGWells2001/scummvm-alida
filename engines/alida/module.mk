MODULE := engines/alida

MODULE_OBJS := bootstrap.o media.o metaengine.o projector.o script.o script_runtime.o

ifeq ($(ENABLE_ALIDA), DYNAMIC_PLUGIN)
PLUGIN := 1
endif

include $(srcdir)/rules.mk

DETECT_OBJS += $(MODULE)/detection.o
