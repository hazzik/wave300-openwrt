include $(TOPDIR)/rules.mk
include $(INCLUDE_DIR)/kernel.mk

PKG_NAME:=wave300
PKG_VERSION:=$(shell perl $(WAVE300_ROOT)/src/support/mtlk_ver.pl -g < $(WAVE300_ROOT)/src/mtlk_version)
PKG_RELEASE:=1
PKG_LICENSE:=GPL-2.0-only

GPL_TARBALL:=o2_IAD_6441_FW_1.01.40-GPL.tar.bz2
USE_SOURCE_DIR?=$(WAVE300_ROOT)/src

include $(INCLUDE_DIR)/package.mk

define Download/gpl
  FILE:=$(GPL_TARBALL)
  URL:=https://library.telefonica.de/firmware \
	https://web.archive.org/web/20261211095633/https://library.telefonica.de/firmware
  HASH:=8f05f014017a56ddb2d95e8d4eaae52f0c5ec6b99220119daf4881c7b6222973
endef
$(eval $(call Download,gpl))

define KernelPackage/ltq-wave300
  SUBMENU:=Wireless Drivers
  TITLE:=Lantiq WAVE300 driver
  DEPENDS:=@TARGET_lantiq @PCI_SUPPORT
  FILES:= \
	$(PKG_BUILD_DIR)/builds/openwrt/tools/mtlkroot/mtlkroot.ko \
	$(PKG_BUILD_DIR)/builds/openwrt/wireless/driver/mtlk.ko
endef

define KernelPackage/ltq-wave300/description
  Driver for the Lantiq WAVE300 802.11a/b/g/n PCI card.
endef

ifdef USE_SOURCE_DIR
define Build/Prepare
	$(Build/Prepare/Default)
	[ -f $(PKG_BUILD_DIR)/wireless/driver/rflib/Makefile.am ] || \
		$(WAVE300_ROOT)/scripts/extract-vendor-files.sh $(DL_DIR)/$(GPL_TARBALL) $(PKG_BUILD_DIR)
endef
else
define Build/Prepare
	mkdir -p $(PKG_BUILD_DIR)
	$(CP) $(WAVE300_ROOT)/src/. $(PKG_BUILD_DIR)
	$(WAVE300_ROOT)/scripts/extract-vendor-files.sh $(DL_DIR)/$(GPL_TARBALL) $(PKG_BUILD_DIR)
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
