add_executable(bench_c_varint bench_c_varint.c)
target_link_libraries(bench_c_varint PRIVATE c_varint::c_varint ${CMAKE_DL_LIBS})
target_compile_options(bench_c_varint PRIVATE -O2 -Wall -Wextra)
# Export symbols (-rdynamic) so dlsym can find the ifunc entry points when
# the library is linked statically. The benchmark uses that to report which
# implementation each ifunc resolved to.
set_target_properties(bench_c_varint PROPERTIES ENABLE_EXPORTS ON)
