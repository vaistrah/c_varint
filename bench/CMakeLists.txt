add_executable(bench_c_varint bench_c_varint.c)
target_link_libraries(bench_c_varint PRIVATE c_varint::c_varint m)
target_compile_options(bench_c_varint PRIVATE -O2 -Wall -Wextra)
