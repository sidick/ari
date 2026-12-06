# The server program, C:ARI.

add_executable(ARI
    main.c
)

target_link_libraries(ARI PRIVATE ari_core)
