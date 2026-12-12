include $(TOPDIR)/rules.mk

PKG_NAME:=wave300-vendor
PKG_VERSION:=1.01.40
PKG_RELEASE:=1

PKG_SOURCE:=o2_IAD_6441_FW_1.01.40-GPL.tar.bz2
PKG_SOURCE_URL:=https://library.telefonica.de/firmware \
	https://web.archive.org/web/20261211095633/https://library.telefonica.de/firmware
PKG_HASH:=8f05f014017a56ddb2d95e8d4eaae52f0c5ec6b99220119daf4881c7b6222973

include $(INCLUDE_DIR)/package.mk

# OpenWrt makes every package other than a kmod depend on libc.
PKG_DEFAULT_DEPENDS:=

VENDOR_DIR:=$(PKG_SOURCE:.tar.bz2=)
IMAGES:=$(VENDOR_DIR)/package/feeds/ltq_feeds_wave/lq-wave-300/files/root/mtlk/images
RFLIB:=$(VENDOR_DIR)/dl/*.rflib.*

define Package/wave300-vendor
  TITLE:=Lantiq WAVE300 files from the vendor tarball
  DEPENDS:=@TARGET_lantiq
  BUILDONLY:=1
endef

define Build/Prepare
	$(HOST_TAR) -xf $(DL_DIR)/$(PKG_SOURCE) -C $(PKG_BUILD_DIR) -I lbzip2 --occurrence=1 \
		$(IMAGES)/fw $(IMAGES)/progmodels/wave300 --wildcards '$(RFLIB)'
endef

define Build/Compile
endef

define Build/InstallDev
	$(INSTALL_DIR) $(1)/wave300-vendor
	$(CP) $(PKG_BUILD_DIR)/$(RFLIB) $(PKG_BUILD_DIR)/$(IMAGES)/fw $(1)/wave300-vendor/
	$(CP) $(PKG_BUILD_DIR)/$(IMAGES)/progmodels/wave300 $(1)/wave300-vendor/progmodels
endef

$(eval $(call BuildPackage,wave300-vendor))
