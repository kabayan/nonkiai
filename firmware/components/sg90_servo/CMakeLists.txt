# SG90 サーボ（DLS-250）。sg90 プロジェクト（../sg90/firmware/components/sg90_servo）の部品を nonkiact2 へ写し、
# 話している間だけ往復する動き（sg90_motion）と、ハードの付け外しの順序（sg90_ctl）を足した。
# sg90_motion.c / sg90_ctl.c は ESP-IDF に依存しない純粋な C で、ホストの gcc で試験できる（tools/test_servo_motion.py）。
idf_component_register(
    SRCS "sg90_servo.c" "sg90_motion.c" "sg90_ctl.c"
    INCLUDE_DIRS "include"
    REQUIRES esp_driver_ledc esp_driver_gpio esp_hw_support
)
