cmake_minimum_required(VERSION 3.20.0)
find_package(Zephyr REQUIRED HINTS $ENV{ZEPHYR_BASE})
project(batchfdm_bench)

target_sources(app PRIVATE src/main.c src/tmc2209.c src/step_line.c
                           src/step_ramp.c src/homing.c src/preview.c src/preview_shell.c)

if(CONFIG_HTTP_SERVER)
    target_sources(app PRIVATE src/dashboard.c)
    zephyr_linker_sources(SECTIONS dashboard-sections.ld)
    zephyr_linker_section(NAME http_resource_desc_bench_http KVMA RAM_REGION GROUP RODATA_REGION)
endif()
