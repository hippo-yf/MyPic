cmake_minimum_required(VERSION 3.22)
project(MyPic VERSION 1.0.5 LANGUAGES C CXX RC)
add_subdirectory(deps/lunasvg)
add_executable(ViewerApp WIN32 main.cpp imaging.cpp design.cpp browser.cpp archive.cpp viewer.rc)
set_target_properties(ViewerApp PROPERTIES OUTPUT_NAME MyPic MSVC_RUNTIME_LIBRARY MultiThreaded)
set_property(DIRECTORY PROPERTY VS_STARTUP_PROJECT ViewerApp)
target_compile_features(ViewerApp PRIVATE cxx_std_20)
target_compile_definitions(ViewerApp PRIVATE UNICODE _UNICODE NOMINMAX WIN32_LEAN_AND_MEAN)
target_compile_definitions(ViewerApp PRIVATE MYPIC_VERSION="${PROJECT_VERSION}"
    MYPIC_VERSION_NUM=${PROJECT_VERSION_MAJOR},${PROJECT_VERSION_MINOR},${PROJECT_VERSION_PATCH},0)
target_link_libraries(ViewerApp PRIVATE winhttp windowsapp shcore crypt32 comctl32)
target_compile_options(ViewerApp PRIVATE "$<$<COMPILE_LANGUAGE:CXX>:/utf-8;/W4;/permissive-;/EHsc>")
target_link_libraries(ViewerApp PRIVATE windowscodecs d2d1 dwrite d3d11 dxgi dwmapi shlwapi shell32 ole32 oleaut32 uuid comdlg32 gdi32 msimg32)

target_include_directories(ViewerApp SYSTEM PRIVATE deps/include)
target_link_directories(ViewerApp PRIVATE deps/lib)
target_link_libraries(ViewerApp PRIVATE turbojpeg-static libwebpdemux libwebp lunasvg)

if(MSVC)
  # Let the linker fold identical functions and discard unused data across
  # translation units. Keep the decoder's speed optimizations enabled.
  foreach(target ViewerApp lunasvg)
    target_compile_options(${target} PRIVATE
      "$<$<AND:$<CONFIG:Release>,$<COMPILE_LANGUAGE:C,CXX>>:/GL;/Gy;/Gw;/GF>")
  endforeach()
  set_property(SOURCE main.cpp smoke.cpp APPEND PROPERTY COMPILE_OPTIONS "$<$<CONFIG:Release>:/Os>")
endif()

# Direct IDE builds publish after linking. The public target also repairs a
# missing Bin or refreshes documentation when no compilation was necessary.
set(publish "${CMAKE_COMMAND}" "-DAPP=$<TARGET_FILE:ViewerApp>" -P "${CMAKE_CURRENT_SOURCE_DIR}/publish.cmake")
add_custom_command(TARGET ViewerApp POST_BUILD COMMAND ${publish} VERBATIM)
add_custom_target(MyPic ALL COMMAND ${publish} DEPENDS ViewerApp VERBATIM)


add_executable(ViewerTest EXCLUDE_FROM_ALL smoke.cpp imaging.cpp design.cpp browser.cpp archive.cpp viewer.rc)
foreach(target ViewerApp ViewerTest)
  if(MSVC)
    target_link_options(${target} PRIVATE "$<$<CONFIG:Release>:/LTCG;/OPT:REF;/OPT:ICF;/INCREMENTAL:NO>")
  endif()
  add_custom_command(TARGET ${target} POST_BUILD COMMAND ${CMAKE_COMMAND} -E copy_if_different
    "${CMAKE_CURRENT_SOURCE_DIR}/deps/7zip/7z.dll" "$<TARGET_FILE_DIR:${target}>/7z.dll" VERBATIM)
endforeach()
foreach(prop COMPILE_FEATURES COMPILE_DEFINITIONS COMPILE_OPTIONS INCLUDE_DIRECTORIES LINK_DIRECTORIES LINK_LIBRARIES MSVC_RUNTIME_LIBRARY)
  get_target_property(value ViewerApp ${prop})
  set_property(TARGET ViewerTest PROPERTY ${prop} "${value}")
endforeach()
target_compile_definitions(ViewerTest PRIVATE MYPIC_TEST)

