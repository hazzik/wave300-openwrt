include $(TOPDIR)/rules.mk

PKG_NAME:=wave300-rflib
PKG_VERSION:=3.4.2.0.42
PKG_RELEASE:=1

# The rflib tarball exists only inside the vendor tarball, so the download
# copies it from package/wave300-vendor.
PKG_SOURCE:=lq-wave-300-03.04.02.00.42.7226abd10036.rflib.wls.src.tar.bz2
PKG_SOURCE_URL:=file://$(STAGING_DIR)/wave300-vendor
PKG_HASH:=dfe5a5701805af21bccbfcef369c49c4ccdf31e1006444443cfceab79ec981c4
PKG_BUILD_DEPENDS:=wave300-vendor
# The tarball's top folder.
PKG_BUILD_DIR:=$(BUILD_DIR)/lq-wave-300-03.04.02.00.42.7226abd10036.wls.src

include $(INCLUDE_DIR)/package.mk

# OpenWrt makes every package other than a kmod depend on libc.
# This package builds nothing.
PKG_DEFAULT_DEPENDS:=

define Package/wave300-rflib
  TITLE:=Lantiq WAVE300 radio library source
  DEPENDS:=@TARGET_lantiq
  BUILDONLY:=1
endef

define Build/Compile
endef

# Use Build/InstallDev to build a package without an .apk.
define Build/InstallDev
	$(CP) $(PKG_BUILD_DIR)/wireless/driver/rflib $(1)/wave300-rflib
endef

$(eval $(call BuildPackage,wave300-rflib))
