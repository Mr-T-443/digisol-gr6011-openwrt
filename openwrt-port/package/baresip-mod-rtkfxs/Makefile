# SPDX-License-Identifier: GPL-2.0-only

include $(TOPDIR)/rules.mk

PKG_NAME:=baresip-mod-rtkfxs
PKG_VERSION:=34.0
PKG_RELEASE:=2
PKG_LICENSE:=GPL-2.0-only

include $(INCLUDE_DIR)/package.mk

define Package/baresip-mod-rtkfxs
  SECTION:=net
  CATEGORY:=Network
  SUBMENU:=Telephony
  TITLE:=Baresip audio and handset control for /dev/rtkfxs0
  DEPENDS:=+baresip +libre +libpthread
endef

define Package/baresip-mod-rtkfxs/description
  Single-line FXS audio source/player and handset event bridge for
  DIGISOL DG-GR6011 /dev/rtkfxs0 (8 kHz S16LE mono, 10 ms frames).
  Zero SIP credentials and zero firmware blobs.
endef

# Staged by scripts/build-local.sh with cmp -s check against target UAPI header.
RTKFXS_UAPI_H?=$(if $(wildcard $(CURDIR)/src/rtkfxs.h),$(CURDIR)/src/rtkfxs.h,$(TOPDIR)/target/linux/realtek/files-6.18/include/uapi/linux/rtkfxs.h)

define Build/Prepare
	$(INSTALL_DIR) $(PKG_BUILD_DIR)
	$(CP) ./src/*.c ./src/*.h $(PKG_BUILD_DIR)/
	$(CP) $(RTKFXS_UAPI_H) $(PKG_BUILD_DIR)/rtkfxs.h
endef

define Build/Compile
	$(TARGET_CC) $(TARGET_CPPFLAGS) $(TARGET_CFLAGS) \
		-std=c11 -Os -Wall -fPIC -shared -pthread \
		-I$(PKG_BUILD_DIR) \
		-I$(STAGING_DIR)/usr/include/re \
		-I$(STAGING_DIR)/usr/include/rem \
		$(PKG_BUILD_DIR)/rtkfxs_mod.c $(PKG_BUILD_DIR)/rtkfxs_core.c \
		$(TARGET_LDFLAGS) -lbaresip -lre -o $(PKG_BUILD_DIR)/rtkfxs.so
endef

define Package/baresip-mod-rtkfxs/install
	$(INSTALL_DIR) $(1)/usr/lib/baresip/modules
	$(INSTALL_DATA) $(PKG_BUILD_DIR)/rtkfxs.so $(1)/usr/lib/baresip/modules/
	$(INSTALL_DIR) $(1)/etc/init.d
	$(INSTALL_BIN) ./files/baresip-rtkfxs.init $(1)/etc/init.d/baresip-rtkfxs
	$(INSTALL_DIR) $(1)/usr/sbin
	$(INSTALL_BIN) ./files/gr6011-voip-setup $(1)/usr/sbin/
	$(INSTALL_DIR) $(1)/etc/baresip
	$(INSTALL_DATA) ./files/config.template $(1)/etc/baresip/
	$(INSTALL_DATA) ./files/accounts.template $(1)/etc/baresip/
endef

$(eval $(call BuildPackage,baresip-mod-rtkfxs))
