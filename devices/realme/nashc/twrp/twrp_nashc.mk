$(call inherit-product, vendor/twrp/config/common.mk)

PRODUCT_NAME := twrp_nashc
PRODUCT_DEVICE := nashc
PRODUCT_BRAND := realme
PRODUCT_MODEL := RMX3085
PRODUCT_MANUFACTURER := realme

PRODUCT_BUILD_PROP_OVERRIDES += \
    DeviceName=RMX3085L1 \
    DeviceProduct=RMX3085
