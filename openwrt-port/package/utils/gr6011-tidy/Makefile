# SPDX-License-Identifier: GPL-2.0-only

include $(TOPDIR)/rules.mk

PKG_NAME:=gr6011-tidy
PKG_VERSION:=1.0.0
PKG_RELEASE:=1
PKG_LICENSE:=GPL-2.0-only

include $(INCLUDE_DIR)/package.mk

define Package/gr6011-tidy
  SECTION:=utils
  CATEGORY:=Utilities
  TITLE:=Lightweight threshold-gated RAM and /tmp hygiene tool for DG-GR6011
  DEPENDS:=
endef

define Package/gr6011-tidy/description
  Tiny standalone C11 utility that checks MemAvailable, Dirty pages, Cached,
  SReclaimable, conntrack utilization, and /tmp usage. Reclaims caches only
  when MemAvailable drops below configured thresholds with a RAM-only cooldown,
  avoiding unnecessary SPI-NOR wear. Zero external libraries.
endef

define Build/Prepare
	$(INSTALL_DIR) $(PKG_BUILD_DIR)
	$(CP) ./src/* $(PKG_BUILD_DIR)/
endef

define Build/Compile
	$(TARGET_CC) $(TARGET_CPPFLAGS) $(TARGET_CFLAGS) \
		-std=c11 -Os -Wall -Wextra -Werror \
		-ffunction-sections -fdata-sections \
		$(PKG_BUILD_DIR)/gr6011_tidy.c \
		$(TARGET_LDFLAGS) -Wl,--gc-sections \
		-o $(PKG_BUILD_DIR)/gr6011-tidy
endef

define Package/gr6011-tidy/install
	$(INSTALL_DIR) $(1)/usr/sbin
	$(INSTALL_BIN) $(PKG_BUILD_DIR)/gr6011-tidy $(1)/usr/sbin/gr6011-tidy
endef

$(eval $(call BuildPackage,gr6011-tidy))
