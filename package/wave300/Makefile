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
  EXTRA_DEPENDS:=kmod-cfg80211 (=$(LINUX_VERSION).$(subst -,-r,$(shell cat $(PKG_INFO_DIR)/kmod-cfg80211.version)))
  FILES:= \
	$(PKG_BUILD_DIR)/builds/openwrt/tools/mtlkroot/mtlkroot.ko \
	$(PKG_BUILD_DIR)/builds/openwrt/wireless/driver/mtlk.ko
  AUTOLOAD:=$(call AutoProbe,mtlkroot mtlk)
  MODPARAMS.mtlk:=ap=1
endef

# The image builds kmod-cfg80211. A DEPENDS on it would make every driver
# build compile mac80211 again, so the driver takes the version and the
# modules of the image's kmod-cfg80211 instead.
define Package/kmod-ltq-wave300/extra_provides
	cat $(PKG_INFO_DIR)/kmod-cfg80211.provides;
endef

define KernelPackage/ltq-wave300/description
  Driver for the Lantiq WAVE300 802.11a/b/g/n PCI card.
endef

# rsync rewrites only the files whose content differs from the staged rflib.
# The build regenerates Makefile.in.
define Build/Prepare/rflib
	rsync -rc --exclude=Makefile.in $(STAGING_DIR)/wave300-rflib/ \
		$(PKG_BUILD_DIR)/wireless/driver/rflib/
endef

# Each image build stages the backports headers again with new file times.
# rsync keeps the times of the headers whose content did not change, so the
# driver does not compile every object again. mac80211's own wpa.h stays
# out: it would take the place of the driver's wpa.h.
BACKPORTS_INC:=$(PKG_BUILD_DIR)/builds/backports

define Build/Prepare/backports
	rsync -rc --mkpath --delete --exclude=/mac80211/wpa.h \
		$(STAGING_DIR)/usr/include/mac80211 \
		$(STAGING_DIR)/usr/include/mac80211-backport \
		$(BACKPORTS_INC)/
endef

# The version of cfg80211 from backports, for example 6.18.55-2, as
# KERNEL_VERSION() computes it: the driver's cfg80211 ops depend on it.
# $(PKG_INFO_DIR)/kmod-cfg80211.version exists once kmod-cfg80211 is built.
CFG80211_VERSION:=$(subst ., ,$(firstword $(subst -, ,$(shell cat $(PKG_INFO_DIR)/kmod-cfg80211.version 2>/dev/null))))
CFG80211_VERSION_CODE:=$(if $(word 3,$(CFG80211_VERSION)),$(shell echo $$(( $(word 1,$(CFG80211_VERSION)) * 65536 + $(word 2,$(CFG80211_VERSION)) * 256 + $(word 3,$(CFG80211_VERSION)) ))))

# The flags with which OpenWrt builds mt76 against backports, with
# mac80211-backport before mac80211-backport/uapi. In the other order, Linux
# 6.6's net/genetlink.h does not get the kernel's GENL_NAMSIZ and GENL_HDRLEN.
NOSTDINC_FLAGS:= \
	$(KERNEL_NOSTDINC_FLAGS) \
	-I$(BACKPORTS_INC)/mac80211-backport \
	-I$(BACKPORTS_INC)/mac80211-backport/uapi \
	-I$(BACKPORTS_INC)/mac80211/uapi \
	-I$(BACKPORTS_INC)/mac80211 \
	-include backport/autoconf.h \
	-include backport/backport.h \
	$(if $(CFG80211_VERSION_CODE),-DMTLK_CFG80211_VERSION=$(CFG80211_VERSION_CODE))

ifdef USE_SOURCE_DIR
define Build/Prepare
	$(Build/Prepare/Default)
	$(Build/Prepare/rflib)
	$(Build/Prepare/backports)
endef
else
define Build/Prepare
	mkdir -p $(PKG_BUILD_DIR)
	$(CP) $(WAVE300_ROOT)/src/. $(PKG_BUILD_DIR)
	$(Build/Prepare/rflib)
	$(Build/Prepare/backports)
endef
endif

define Build/Configure
endef

define Build/Compile
	cd $(PKG_BUILD_DIR) && \
	export TARGET_CROSS="$(TARGET_CROSS)" LINUX_KARCH="$(LINUX_KARCH)" \
		KERNEL_DIR="$(LINUX_DIR)" APP_TOOLCHAIN_DIR="$(TOOLCHAIN_DIR)" \
		KERNEL_MAKE_EXT_PARAMS='NOSTDINC_FLAGS="$(NOSTDINC_FLAGS)"' \
		KBUILD_EXTRA_SYMBOLS="$(PKG_SYMVERS_DIR)/mac80211.symvers" && \
	{ [ -f .config ] || $(MAKE) defconfig MINICONFIG=support/openwrt.config; } && \
	$(MAKE)
endef

$(eval $(call KernelPackage,ltq-wave300))
