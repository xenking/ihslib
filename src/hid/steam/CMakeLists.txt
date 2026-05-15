add_library(ihslib-hid-steam STATIC)
target_link_libraries(ihslib-hid-steam PUBLIC ihslib PRIVATE ihs-protobuf ${SDL2_LIBRARIES})
target_include_directories(ihslib-hid-steam PUBLIC include SYSTEM PUBLIC ${SDL2_INCLUDE_DIRS} PRIVATE ../.. src)
add_subdirectory(src)
