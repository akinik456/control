idf_component_register(
    SRCS "main.c" "st7735.c" "lynra_display.c"
    INCLUDE_DIRS "."
    REQUIRES driver
)
