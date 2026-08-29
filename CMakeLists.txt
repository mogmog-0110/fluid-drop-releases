# src/web は WebGPU + emscripten 専用。Windows のビルドには入れない
# (ビルドは tools/build_web.py が持つ)
file(GLOB FT_SRC CONFIGURE_DEPENDS "${CMAKE_CURRENT_SOURCE_DIR}/src/*.cpp")
add_executable(fluidtetris main.cpp ${FT_SRC})
target_include_directories(fluidtetris PRIVATE "${CMAKE_CURRENT_SOURCE_DIR}/src")
target_link_libraries(fluidtetris PRIVATE mitiru)
# main.cpp の #pragma comment(lib,...) は新しい src/*.cpp の TU には効かないため明示リンク
target_link_libraries(fluidtetris PRIVATE d3d12 dxgi d3dcompiler winmm xinput9_1_0)
target_compile_definitions(fluidtetris PRIVATE MITIRU_SOURCE_DIR="${CMAKE_SOURCE_DIR}")

# windows.h の min/max マクロと巨大ヘッダはビルド全体の性質なので、
# ソース側の #define 合戦ではなくここで一度だけ決める。
if(WIN32)
	target_compile_definitions(fluidtetris PRIVATE NOMINMAX WIN32_LEAN_AND_MEAN)
endif()

# DualShock 等の XInput 非対応パッド: ローカルの SDL2 開発パッケージがあれば
# SdlGamepadInput（エンジン #32 のバックエンド）を有効化する
set(FT_SDL2_DIR "E:/user/sdl2dev/SDL2-2.30.9")
if(WIN32 AND EXISTS "${FT_SDL2_DIR}/include/SDL.h")
	target_compile_definitions(fluidtetris PRIVATE MITIRU_HAS_SDL2=1 SDL_MAIN_HANDLED=1)
	target_include_directories(fluidtetris PRIVATE "${FT_SDL2_DIR}/include")
	target_link_libraries(fluidtetris PRIVATE "${FT_SDL2_DIR}/lib/x64/SDL2.lib")
	add_custom_command(TARGET fluidtetris POST_BUILD
		COMMAND ${CMAKE_COMMAND} -E copy_if_different
			"${FT_SDL2_DIR}/lib/x64/SDL2.dll"
			"$<TARGET_FILE_DIR:fluidtetris>/SDL2.dll"
		COMMENT "fluidtetris: copying SDL2.dll (gamepad backend)")
endif()

# HTML HUD アセットを exe 隣へコピー（CEF が assets/hud.html を解決できるように）
add_custom_command(TARGET fluidtetris POST_BUILD
	COMMAND ${CMAKE_COMMAND} -E copy_directory
		"${CMAKE_CURRENT_SOURCE_DIR}/assets"
		"$<TARGET_FILE_DIR:fluidtetris>/assets"
	COMMENT "fluidtetris: copying assets/ to runtime directory")

# CEF ランタイム一式（libcef.dll / Resources / サブプロセス）を exe 隣へ配備
# （hello_cef_overlay と同じインライン展開）
if(WIN32 AND CEF_FOUND AND TARGET MitiruCefHelper)
	add_dependencies(fluidtetris MitiruCefHelper)
	add_custom_command(TARGET fluidtetris POST_BUILD
		COMMAND ${CMAKE_COMMAND} -E copy_if_different
			"$<TARGET_FILE:MitiruCefHelper>"
			"$<TARGET_FILE_DIR:fluidtetris>/MitiruCefHelper.exe"
		COMMENT "fluidtetris: copying MitiruCefHelper.exe (CEF subprocess)")
	add_custom_command(TARGET fluidtetris POST_BUILD
		COMMAND ${CMAKE_COMMAND} -E copy_directory
			"${CEF_BINARY_DIR}"
			"$<TARGET_FILE_DIR:fluidtetris>"
		COMMENT "fluidtetris: copying CEF binary runtime")
	add_custom_command(TARGET fluidtetris POST_BUILD
		COMMAND ${CMAKE_COMMAND} -E copy_directory
			"${CEF_RESOURCE_DIR}"
			"$<TARGET_FILE_DIR:fluidtetris>"
		COMMENT "fluidtetris: copying CEF resources")
endif()

