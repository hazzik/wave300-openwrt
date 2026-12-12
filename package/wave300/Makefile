include $(TOPDIR)/rules.mk
include $(INCLUDE_DIR)/kernel.mk

PKG_NAME:=wave300
PKG_VERSION:=$(shell perl $(WAVE300_ROOT)/src/support/mtlk_ver.pl -g < $(WAVE300_ROOT)/src/mtlk_version)
PKG_RELEASE:=1
PKG_LICENSE:=GPL-2.0-only

PKG_BUILD_DEPENDS:=wave300-rflib
USE_SOURCE_DIR?=$(WAVE300_ROOT)/src

include $(INCLUDE_DIR)/package.mk

define KernelPackage/ltq-wave300
  SUBMENU:=Wireless Drivers
  TITLE:=Lantiq WAVE300 driver
  DEPENDS:=@TARGET_lantiq @PCI_SUPPORT +ltq-wave300-firmware
  FILES:= \
	$(PKG_BUILD_DIR)/builds/openwrt/tools/mtlkroot/mtlkroot.ko \
	$(PKG_BUILD_DIR)/builds/openwrt/wireless/driver/mtlk.ko
endef

define KernelPackage/ltq-wave300/description
  Driver for the Lantiq WAVE300 802.11a/b/g/n PCI card.
endef

define Build/Prepare/rflib
	[ -f $(PKG_BUILD_DIR)/wireless/driver/rflib/Makefile.am ] || \
		$(CP) $(STAGING_DIR)/wave300-rflib $(PKG_BUILD_DIR)/wireless/driver/rflib
endef

ifdef USE_SOURCE_DIR
define Build/Prepare
	$(Build/Prepare/Default)
	$(Build/Prepare/rflib)
endef
else
define Build/Prepare
	mkdir -p $(PKG_BUILD_DIR)
	$(CP) $(WAVE300_ROOT)/src/. $(PKG_BUILD_DIR)
	$(Build/Prepare/rflib)
endef
endif

define Build/Configure
endef

define Build/Compile
	cd $(PKG_BUILD_DIR) && \
	export TARGET_CROSS="$(TARGET_CROSS)" LINUX_KARCH="$(LINUX_KARCH)" \
		KERNEL_DIR="$(LINUX_DIR)" APP_TOOLCHAIN_DIR="$(TOOLCHAIN_DIR)" && \
	{ [ -f .config ] || $(MAKE) defconfig MINICONFIG=support/openwrt.config; } && \
	$(MAKE)
endef

$(eval $(call KernelPackage,ltq-wave300))
