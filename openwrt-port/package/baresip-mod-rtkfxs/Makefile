# SPDX-License-Identifier: GPL-2.0-only

include $(TOPDIR)/rules.mk

PKG_NAME:=baresip-mod-rtkfxs
PKG_VERSION:=33.0
PKG_RELEASE:=1
PKG_LICENSE:=GPL-2.0-only

include $(INCLUDE_DIR)/package.mk

define Package/baresip-mod-rtkfxs
  SECTION:=net
  CATEGORY:=Network
  SUBMENU:=Telephony
  TITLE:=Baresip audio and handset control for /dev/rtkfxs0
  DEPENDS:=+baresip +libre +libpthread
endef

RTKFXS_UAPI:=$(TOPDIR)/target/linux/realtek/files-6.18/include/uapi/linux

define Build/Prepare
	$(INSTALL_DIR) $(PKG_BUILD_DIR)
	$(CP) ./src/*.c ./src/*.h $(RTKFXS_UAPI)/rtkfxs.h $(PKG_BUILD_DIR)/
endef

define Build/Compile
	$(TARGET_CC) $(TARGET_CPPFLAGS) $(TARGET_CFLAGS) \
		-std=c11 -fPIC -shared -pthread -I$(PKG_BUILD_DIR) \
		-I$(STAGING_DIR)/usr/include/re \
		$(PKG_BUILD_DIR)/rtkfxs_mod.c $(PKG_BUILD_DIR)/rtkfxs_core.c \
		$(TARGET_LDFLAGS) -lbaresip -lre -o $(PKG_BUILD_DIR)/rtkfxs.so
endef

define Package/baresip-mod-rtkfxs/install
	$(INSTALL_DIR) $(1)/usr/lib/baresip/modules
	$(INSTALL_DATA) $(PKG_BUILD_DIR)/rtkfxs.so $(1)/usr/lib/baresip/modules/
endef

$(eval $(call BuildPackage,baresip-mod-rtkfxs))
