add_executable(test_c_varint test_c_varint.c)
target_link_libraries(test_c_varint PRIVATE c_varint::c_varint)
# The implementation variants are non-static and exported by default, so the
# test can call each one directly instead of only the ifunc-selected one.
target_compile_definitions(test_c_varint PRIVATE C_VARINT_TEST_INTERNALS)
target_compile_options(test_c_varint PRIVATE -Wall -Wextra)

add_test(NAME c_varint COMMAND test_c_varint)
