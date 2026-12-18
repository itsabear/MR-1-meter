# the renderer and the wire format are shared unchanged with the plugin
set(R ../../../render)
set(S ../../../shared)
idf_component_register(SRCS "main.c" "${R}/src/render.c" "${R}/src/font5x7.c" "${R}/src/touch.c" "${R}/src/logo.c" "${R}/src/pet.c" "${S}/src/wire.c"
                       INCLUDE_DIRS "." "${R}/include" "${S}/include")
target_compile_definitions(${COMPONENT_LIB} PRIVATE MR_RGB565)
