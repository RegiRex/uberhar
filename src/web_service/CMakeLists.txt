add_library(web_service STATIC EXCLUDE_FROM_ALL
    announce_room_json.cpp
    announce_room_json.h
    precompiled_headers.h
    web_backend.cpp
    web_backend.h
)

create_target_directory_groups(web_service)

target_compile_definitions(web_service PUBLIC -DENABLE_WEB_SERVICE)
target_link_libraries(web_service PRIVATE citra_common network json-headers httplib)
target_link_libraries(web_service PUBLIC ${OPENSSL_LIBS})
if (CITRA_USE_PRECOMPILED_HEADERS)
    target_precompile_headers(web_service PRIVATE precompiled_headers.h)
endif()
