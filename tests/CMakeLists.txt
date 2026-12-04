add_executable(test_c_varint test_c_varint.c)
target_link_libraries(test_c_varint PRIVATE c_varint::c_varint)
target_compile_options(test_c_varint PRIVATE -Wall -Wextra)

add_test(NAME c_varint COMMAND test_c_varint)
