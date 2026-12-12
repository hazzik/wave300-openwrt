include $(TOPDIR)/rules.mk

PKG_NAME:=wave300-firmware
PKG_VERSION:=3.4.2.40.05.4123
PKG_RELEASE:=1

PKG_BUILD_DEPENDS:=wave300-vendor

include $(INCLUDE_DIR)/package.mk

# OpenWrt makes every package other than a kmod depend on libc.
# The firmware package holds only data files.
PKG_DEFAULT_DEPENDS:=

FW:=$(STAGING_DIR)/wave300-vendor/fw
PM:=$(STAGING_DIR)/wave300-vendor/progmodels

define Package/ltq-wave300-firmware
  SECTION:=firmware
  CATEGORY:=Firmware
  TITLE:=Lantiq WAVE300 firmware
  DEPENDS:=@TARGET_lantiq
  PKGARCH:=all
endef

define Package/ltq-wave300-firmware/description
  AP firmware and the ProgModels of the Lantiq WAVE300 for board type 0x38:
  5 GHz for revision A, 2.4 GHz for revision B.
endef

define Build/Compile
endef

define Package/ltq-wave300-firmware/install
	$(INSTALL_DIR) $(1)/lib/firmware
	$(INSTALL_DATA) $(FW)/contr_lm.bin $(FW)/ap_upper_wave300.bin $(1)/lib/firmware/
	$(INSTALL_DATA) $(PM)/ProgModel_*CB_wave300.bin \
		$(PM)/ProgModel_A_*CB_38_RevA_wave300.bin \
		$(PM)/ProgModel_BG_*CB_38_RevB_wave300.bin $(1)/lib/firmware/
endef

$(eval $(call BuildPackage,ltq-wave300-firmware))
