idf_component_register(SRCS "main.c" "lcd.c" "fx.c" "standby.c" "standby_font.c" INCLUDE_DIRS ".")
# the light is drawn a pixel at a time: speed matters there, size everywhere else
set_source_files_properties(fx.c PROPERTIES COMPILE_OPTIONS "-O2")
