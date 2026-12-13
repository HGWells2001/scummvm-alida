MODULE := engines/alida

MODULE_OBJS := media.o metaengine.o projector.o script.o

ifeq ($(ENABLE_ALIDA), DYNAMIC_PLUGIN)
PLUGIN := 1
endif

include $(srcdir)/rules.mk

DETECT_OBJS += $(MODULE)/detection.o
