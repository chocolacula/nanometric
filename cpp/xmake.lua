set_xmakever("3.0.0")

set_project("nanometric")
set_version("0.0.1")

includes("xmake/*.lua")

add_rules("mode.debug", "mode.release")
add_rules("plugin.compile_commands.autoupdate", {outputdir = "build"})
add_rules("test", "bench", "sanitize", "coverage")

set_languages("c++23")
set_warnings("all")

if has_config("test") then
  add_requires("simdjson v4.6.6")
end

target("nanometric")
  set_kind("static")
  add_includedirs("include", {public = true})
  add_includedirs("src")
  add_files("src/**.cpp|**_test.cpp|**_bench.cpp|nanometric/host/*.cpp")

  if is_plat("linux") then
    add_files("src/nanometric/host/linux.cpp")
  elseif is_plat("macosx") then
    add_files("src/nanometric/host/macos.cpp")
    add_frameworks("CoreFoundation", "IOKit", {public = true})
  end

  add_headerfiles("include(/**/*.hpp)")

target("nanometric_test")
  add_includedirs("src")
  add_files("src/**/*_test.cpp|nanometric/host/*.cpp")

  if is_plat("linux") then
    add_files("src/nanometric/host/linux_test.cpp")
  elseif is_plat("macosx") then
    add_files("src/nanometric/host/macos_test.cpp")
  end

  add_deps("nanometric")
  add_packages("simdjson")
  add_defines(format('TEST_DATA="%s"', path.unix(path.join(path.directory(os.scriptdir()), "test"))))

target("nanometric_bench")
  add_files("src/**/*_bench.cpp")
  add_deps("nanometric")
