set_project("PlayBridge")
set_version("0.3.0")
set_languages("c99", "c++20")
set_encodings("utf-8")
add_rules("mode.debug", "mode.release")
option("host_crypto")
    set_default("build/host-openssl")
    set_showmenu(true)
option_end()
option("crypto_backend")
    set_default("boringssl")
    set_values("openssl", "boringssl")
    set_showmenu(true)
option_end()
local boring = get_config("crypto_backend") ~= "openssl"
if boring then
    local crypto_configs = {shared = false, runtimes = is_plat("windows") and "MT" or "c++_static"}
    if is_plat("android") then
        crypto_configs.lto = true
        crypto_configs.cxflags = "-Oz -DOPENSSL_SMALL -ffunction-sections -fdata-sections"
    end
    add_requires("boringssl 2025.11.24", {configs = crypto_configs})
end
if is_plat("android") then
if not boring then add_requires("openssl3 3.5.4", {configs = {shared = false}}) end
target("playbridge")
    set_kind("shared")
    on_load(function (target)
        target:data_add("linkdepfiles", path.join(target:scriptdir(), "exports.map"))
    end)
    set_optimize("smallest")
    set_policy("build.optimization.lto", true)
    add_files("src/*.cpp", "third_party/pdjson/pdjson.c")
    add_includedirs("include", "third_party")
    add_packages(boring and "boringssl" or "openssl3")
    if is_plat("android") then
        add_syslinks("log", "android")
        add_shflags("-Wl,--no-undefined", {force = true})
        add_shflags("-Wl,--exclude-libs,ALL", {force = true})
        add_shflags("-Wl,--gc-sections", "-Wl,--icf=safe", {force = true})
        add_shflags("-Wl,--wrap=__cxa_demangle", {force = true})
        add_shflags("-Wl,--version-script=" .. path.join(os.scriptdir(), "exports.map"), {force = true})
        add_shflags("-Wl,--pack-dyn-relocs=android+relr", {force = true})
        add_shflags("-Wl,-z,max-page-size=16384", {force = true})
        add_cxxflags("-fvisibility=hidden")
        add_cxxflags("-fno-rtti")
        add_cxxflags("-ffunction-sections", "-fdata-sections")
        set_strip("all")
    end
    set_targetdir("../app/src/main/jniLibs/arm64-v8a")
end

if is_plat("android") then
target("exception_tests")
    set_kind("binary")
    set_default(false)
    add_files("src/json_value.cpp", "third_party/pdjson/pdjson.c")
    add_files("tests/exception_tests.cpp", "src/diagnostics.cpp")
    add_includedirs("include", "third_party")
    add_ldflags("-Wl,--wrap=__cxa_demangle", {force = true})
    set_targetdir("build/tests")
end

target("json_tests")
    set_kind("binary")
    set_default(false)
    add_files("tests/json_tests.cpp", "src/json_value.cpp", "third_party/pdjson/pdjson.c")
    add_includedirs("include", "third_party")
    if is_plat("windows") then set_runtimes("MT") end
    set_targetdir("build/tests")

target("protocol_tests")
    set_kind("binary")
    set_default(false)
    add_files("src/json_value.cpp", "third_party/pdjson/pdjson.c")
    add_files("tests/protocol_tests.cpp", "src/wire.cpp", "src/crypto.cpp", "src/video.cpp", "src/bootstrap.cpp", "src/iap2_link.cpp")
    add_includedirs("include", "third_party")
    if boring then add_packages("boringssl") end
    if is_plat("android") then
        if not boring then add_packages("openssl3") end
        add_syslinks("log")
    elseif not boring then
        local prefix = get_config("host_crypto") or "build/host-openssl"
        add_includedirs(path.join(prefix, "include"))
        add_linkdirs(path.join(prefix, "lib"))
        add_links("libcrypto")
        add_syslinks("ws2_32", "crypt32", "advapi32", "user32", "bcrypt")
        set_runtimes("MT")
    end
    if is_plat("windows") then set_runtimes("MT") end
    set_targetdir("build/tests")

if is_plat("android") then
target("network_tests")
    set_kind("binary")
    set_default(false)
    add_files("src/json_value.cpp", "third_party/pdjson/pdjson.c")
    add_files("tests/network_tests.cpp", "src/network.cpp", "src/wire.cpp", "src/crypto.cpp")
    add_includedirs("include", "third_party")
    add_packages(boring and "boringssl" or "openssl3")
    add_syslinks("log")
    add_ldflags("-Wl,--wrap=send", {force = true})
    set_targetdir("build/tests")
end

if is_plat("android") then
target("carplus_tests")
    set_kind("binary")
    set_default(false)
    add_files("src/json_value.cpp", "third_party/pdjson/pdjson.c")
    add_files("tests/carplus_tests.cpp", "src/carlife.cpp", "src/wire.cpp", "src/crypto.cpp", "src/video.cpp")
    add_includedirs("include", "third_party")
    add_packages(boring and "boringssl" or "openssl3")
    add_syslinks("log")
    set_targetdir("build/tests")
end

if is_plat("android") then
target("carlife_tests")
    set_kind("binary")
    set_default(false)
    add_files("src/json_value.cpp", "third_party/pdjson/pdjson.c")
    add_files("tests/carlife_tests.cpp", "src/carlife.cpp", "src/wire.cpp", "src/crypto.cpp", "src/video.cpp")
    add_includedirs("include", "third_party")
    add_packages(boring and "boringssl" or "openssl3")
    add_syslinks("log")
    set_targetdir("build/tests")
end

target("android_auto_tests")
    set_kind("binary")
    set_default(false)
    add_files("src/json_value.cpp", "third_party/pdjson/pdjson.c")
    add_files("tests/android_auto_tests.cpp", "src/android_auto.cpp", "src/wire.cpp", "src/crypto.cpp", "src/video.cpp")
    add_includedirs("include", "third_party")
    if boring then add_packages("boringssl")
    elseif is_plat("android") then add_packages("openssl3")
    else
        local prefix = get_config("host_crypto") or "build/host-openssl"
        add_includedirs(path.join(prefix, "include"))
        add_linkdirs(path.join(prefix, "lib"))
        add_links("libssl", "libcrypto")
    end
    if is_plat("android") then add_syslinks("log")
    else
        set_runtimes("MT")
        add_syslinks("ws2_32", "crypt32", "advapi32", "user32", "bcrypt")
    end
    set_targetdir("build/tests")

if is_plat("windows") then
target("pairing_probe")
    set_kind("binary")
    set_default(false)
    add_files("src/json_value.cpp", "third_party/pdjson/pdjson.c")
    add_files("tests/pairing_probe.cpp", "src/wire.cpp", "src/crypto.cpp", "src/pairing.cpp", "src/channel.cpp", "src/network_win.cpp")
    add_includedirs("include", "third_party")
    if boring then
        add_packages("boringssl")
    else
        local prefix = get_config("host_crypto") or "build/host-openssl"
        add_includedirs(path.join(prefix, "include"))
        add_linkdirs(path.join(prefix, "lib"))
        add_links("libcrypto")
    end
    add_syslinks("ws2_32", "crypt32", "advapi32", "user32", "bcrypt")
    set_runtimes("MT")
    set_targetdir("build/tests")
end
