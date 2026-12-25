function(hub_suite target source tier)
  add_executable(${target} "${CMAKE_CURRENT_FUNCTION_LIST_DIR}/../${tier}_tests/${source}.cpp")
  set_target_properties(${target} PROPERTIES MSVC_RUNTIME_LIBRARY MultiThreaded)
  target_compile_features(${target} PRIVATE cxx_std_20)
  target_compile_definitions(${target} PRIVATE UNICODE _UNICODE NOMINMAX)
  target_compile_options(${target} PRIVATE /utf-8 /UNDEBUG)
  target_link_libraries(${target} PRIVATE d2d1 dwrite dwmapi windowscodecs ole32 winhttp bcrypt windowsapp shell32 rstrtmgr)
  foreach(id IN LISTS ARGN)
    add_test(NAME ${id} COMMAND ${target} ${id} WORKING_DIRECTORY "$<TARGET_FILE_DIR:${target}>")
    set_tests_properties(${id} PROPERTIES LABELS "tier${tier}" TIMEOUT 120)
  endforeach()
endfunction()

hub_suite(ChannelTests offline 0
  release_channel
  repository_url
  install_location
  folder_standard_launch
  version_order
  release_asset)
