# Portable Global Memory Register. No transport or LVGL dependency.
idf_component_register(
    SRCS "src/gmr.cpp" "src/gmr_cabinet.cpp" "src/gmr_water.cpp" "src/gmr_presence.cpp" "src/gmr_ledger.cpp" "collections/dynamic_collections.cpp" "collections/gmr_record.cpp"
    INCLUDE_DIRS "include"
    PRIV_REQUIRES pthread
)
