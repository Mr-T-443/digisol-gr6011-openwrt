# SPDX-License-Identifier: GPL-2.0-only

include $(TOPDIR)/rules.mk

PKG_NAME:=rtkfxs-selftest
PKG_VERSION:=32.0
PKG_RELEASE:=1
PKG_LICENSE:=GPL-2.0-only

include $(INCLUDE_DIR)/package.mk

define Package/rtkfxs-selftest
  SECTION:=utils
  CATEGORY:=Utilities
  TITLE:=/dev/rtkfxs0 selftest CLI for DIGISOL DG-GR6011 FXS
  DEPENDS:=
endef

define Package/rtkfxs-selftest/description
  Zero-dependency C11 diagnostic CLI for /dev/rtkfxs0 (--status, --loopback,
  --watch, and --ring-test hard-capped <= 3000 ms). Contains zero SIP
  credentials and zero vendor firmware blobs.
endef

# Staged into ./src/ by scripts/build-local.sh (with cmp -s sync check against
# tools/rtkfxs_selftest.c and target/linux/realtek/files-6.18/include/uapi/linux/rtkfxs.h).
RTKFXS_SRC_FILE?=$(CURDIR)/src/rtkfxs_selftest.c
RTKFXS_UAPI_H?=$(if $(wildcard $(CURDIR)/src/rtkfxs.h),$(CURDIR)/src/rtkfxs.h,$(TOPDIR)/target/linux/realtek/files-6.18/include/uapi/linux/rtkfxs.h)

# Place rtkfxs_selftest.c under $(PKG_BUILD_DIR)/tools/ so its relative
# #include "../openwrt-port/target/linux/realtek/files-6.18/include/uapi/linux/rtkfxs.h"
# resolves identically inside the OpenWrt build directory without patching source.
define Build/Prepare
	$(INSTALL_DIR) $(PKG_BUILD_DIR)/tools \
		$(PKG_BUILD_DIR)/openwrt-port/target/linux/realtek/files-6.18/include/uapi/linux
	$(CP) $(RTKFXS_UAPI_H) \
		$(PKG_BUILD_DIR)/openwrt-port/target/linux/realtek/files-6.18/include/uapi/linux/rtkfxs.h
	$(CP) $(RTKFXS_SRC_FILE) $(PKG_BUILD_DIR)/tools/rtkfxs_selftest.c
endef

define Build/Compile
	$(TARGET_CC) $(TARGET_CPPFLAGS) $(TARGET_CFLAGS) \
		-std=c11 -Os -Wall -Wextra -Werror -Wformat=2 \
		-D_POSIX_C_SOURCE=200809L \
		$(PKG_BUILD_DIR)/tools/rtkfxs_selftest.c \
		$(TARGET_LDFLAGS) \
		-o $(PKG_BUILD_DIR)/rtkfxs_selftest
endef

define Package/rtkfxs-selftest/install
	$(INSTALL_DIR) $(1)/usr/sbin
	$(INSTALL_BIN) $(PKG_BUILD_DIR)/rtkfxs_selftest $(1)/usr/sbin/rtkfxs_selftest
endef

$(eval $(call BuildPackage,rtkfxs-selftest))
