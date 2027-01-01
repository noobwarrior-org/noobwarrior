find_package(OpenSSL REQUIRED)

CPMAddPackage(
    URI "gh:madler/zlib#v1.3.1"
    OPTIONS "ZLIB_BUILD_STATIC ON" "ZLIB_BUILD_SHARED OFF"
)

if (zlib_ADDED)
    add_library(ZLIB::ZLIB ALIAS zlibstatic)

    set(ZLIB_FOUND TRUE)
    set(ZLIB_LIBRARIES ZLIB::ZLIB)
    set(ZLIB_INCLUDE_DIR ${zlib_SOURCE_DIR})
else()
    message(FATAL_ERROR "Could not add zlib")
endif()


CPMAddPackage(
    URI "gh:facebook/zstd#48c0ed7"
    OPTIONS "ZSTD_BUILD_STATIC ON"
)

# Roblox's binary chunks are LZ4-compressed. The reference implementation only ever writes LZ4,
# which is also the oldest codec every supported engine understands, so the writer needs a real
# encoder rather than just the hand-rolled decoder.
CPMAddPackage(
    URI "gh:lz4/lz4#v1.10.0"
    SOURCE_SUBDIR "build/cmake"
    OPTIONS
    "LZ4_BUILD_CLI OFF"
    "LZ4_BUILD_LEGACY_LZ4C OFF"
    "BUILD_SHARED_LIBS OFF"
    "BUILD_STATIC_LIBS ON"
)

# use old ass curl if we on android cuz google sux
if (ANDROID)
    set(_NW_CURL_REV "curl-8_11_0")
    set(_NW_CURL_SCHANNEL    OFF)
    set(_NW_CURL_SECTRANSP   OFF)
    set(_NW_CURL_DISABLE_NTLM ON)
else()
    set(_NW_CURL_REV "85a895c")
    set(_NW_CURL_SCHANNEL    ON)
    set(_NW_CURL_SECTRANSP   ON)
    set(_NW_CURL_DISABLE_NTLM OFF)
endif()
CPMAddPackage(
    URI "gh:curl/curl#${_NW_CURL_REV}"
    OPTIONS
    "BUILD_CURL_EXE OFF"
    "BUILD_EXAMPLES OFF"
    "BUILD_TESTING OFF"
    "BUILD_SHARED_LIBS OFF"
    "CURL_DISABLE_INSTALL ON"
    "CURL_ENABLE_EXPORT_TARGET OFF"
    "CURL_USE_OPENSSL ON"
    "CURL_USE_SCHANNEL ${_NW_CURL_SCHANNEL}"
    "CURL_USE_SECTRANSP ${_NW_CURL_SECTRANSP}"
    "CURL_DISABLE_NTLM ${_NW_CURL_DISABLE_NTLM}"
    "CURL_USE_ZLIB OFF"
    "CURL_ZLIB OFF"
    "CURL_USE_LIBPSL OFF"
    "USE_LIBIDN2 OFF"
    "CURL_BROTLI OFF"
    "CURL_ZSTD OFF"
    "CURL_LDAP OFF"
    "CURL_LDAPS OFF"
    "USE_NGHTTP2 OFF"
    "CURL_DISABLE_LDAP ON"
    "CURL_DISABLE_LDAPS ON"
    # cpr would otherwise leave HTTP_ONLY on in the cache, which builds curl without SMTP for EmailSender.
    "HTTP_ONLY OFF"
    "ZLIB_FOUND FALSE"
    "CURL_ZLIB_FOUND FALSE"
)

CPMAddPackage(
    URI "gh:libcpr/cpr#1.11.2"
    OPTIONS
    "CPR_ENABLE_SSL ON"
    "CPR_ENABLE_CURL_HTTP_ONLY OFF"
    "CPR_BUILD_TESTS OFF"
    "BUILD_SHARED_LIBS OFF"
    "CMAKE_SKIP_INSTALL_RULES ON"
)

add_library(sqlite3 STATIC ${CMAKE_SOURCE_DIR}/ThirdParty/sqlite3/sqlite3.c)
target_include_directories(sqlite3
    PUBLIC
    $<BUILD_INTERFACE:${CMAKE_SOURCE_DIR}/ThirdParty/sqlite3>
)
# we need this enabled for full text search
target_compile_definitions(sqlite3 PRIVATE SQLITE_ENABLE_FTS5=1)

CPMAddPackage(
    URI "gh:luau-lang/luau#0.741"
    OPTIONS "LUAU_EXTERN_C ON"
)

CPMAddPackage(
    URI "gh:Nerixyz/sol2#c5ab5cf"
)

CPMAddPackage("gh:nlohmann/json#v3.11.3")

# Roblox's voice client deliberately gathers relay candidates only. Core owns
# the lightweight TURN server, its public advertised address and short-lived
# credentials; LocalRCC remains the version-specific WebRTC/RemoteEvent bridge.
# libjuice is MPL-2.0.
if (WIN32 OR CMAKE_SYSTEM_NAME STREQUAL "Linux")
    CPMAddPackage(
        NAME noobwarrior_libjuice
        GITHUB_REPOSITORY "paullouisageneau/libjuice"
        GIT_TAG "5948a4162d37bc213d6051b67ee2876ccc5a99a6"
        # This also changes CPM's source-cache key, bypassing any incomplete
        # checkout left by an interrupted configure.
        GIT_SHALLOW FALSE
        DOWNLOAD_ONLY YES
    )
    if (NOT EXISTS "${noobwarrior_libjuice_SOURCE_DIR}/src/addr.c" OR
        NOT EXISTS "${noobwarrior_libjuice_SOURCE_DIR}/include/juice/juice.h")
        message(FATAL_ERROR
            "libjuice CPM checkout is incomplete at "
            "${noobwarrior_libjuice_SOURCE_DIR}; clear only that package's "
            "CPM cache entry and configure again")
    endif()
    find_package(Threads REQUIRED)

    # Roblox's TURN client starts a replacement allocation after a 438
    # stale-nonce response instead of retrying the existing allocation's
    # Refresh request. libjuice rotates its nonce key at the same ten-minute
    # cadence as allocations, so that replacement receives 437 Allocation
    # Mismatch while the old allocation is still alive and the established ICE
    # path subsequently closes. This relay already uses fixed LAN-only test
    # credentials, so keep its nonce stable for the relay process lifetime.
    # libjuice has no public nonce-lifetime option. Force-include a compatibility
    # header for server.c only, leaving both the pinned source and CPM cache
    # untouched.
    set(noobwarrior_voice_juice_generated_dir
        "${CMAKE_CURRENT_BINARY_DIR}/Generated/libjuice")
    file(MAKE_DIRECTORY "${noobwarrior_voice_juice_generated_dir}")
    file(READ "${noobwarrior_libjuice_SOURCE_DIR}/src/server.h"
        noobwarrior_voice_juice_server_header)
    set(noobwarrior_voice_juice_nonce_definition
        "#define SERVER_NONCE_KEY_LIFETIME 600 * 1000")
    string(FIND "${noobwarrior_voice_juice_server_header}"
        "${noobwarrior_voice_juice_nonce_definition}"
        noobwarrior_voice_juice_nonce_definition_offset)
    if (noobwarrior_voice_juice_nonce_definition_offset EQUAL -1)
        message(FATAL_ERROR
            "Pinned libjuice server nonce implementation changed; update the local TURN compatibility patch")
    endif()
    set(noobwarrior_voice_juice_compat_header
        "${noobwarrior_voice_juice_generated_dir}/server_compat.h")
    file(WRITE
        "${noobwarrior_voice_juice_compat_header}"
        "#include \"server.h\"\n"
        "#undef SERVER_NONCE_KEY_LIFETIME\n"
        "#define SERVER_NONCE_KEY_LIFETIME (INT64_MAX / 2)\n")
    set(noobwarrior_voice_juice_server_source
        "${noobwarrior_libjuice_SOURCE_DIR}/src/server.c")

    # libdatachannel's relay policy filters SDP, but libjuice can still form a direct
    # peer-reflexive pair during connectivity checks. Skip direct pairs when the
    # local offer explicitly requests relay-only mode. Never modify the CPM checkout.
    file(READ "${noobwarrior_libjuice_SOURCE_DIR}/src/agent.c" juice_agent)
    set(direct_pair "if (agent_add_candidate_pair(agent, NULL, remote))")
    string(FIND "${juice_agent}" "${direct_pair}" direct_pair_offset)
    if (direct_pair_offset EQUAL -1)
        message(FATAL_ERROR "Pinned libjuice candidate pairing changed")
    endif()
    string(REPLACE "${direct_pair}"
        [=[if (strncmp(agent->local.ice_ufrag, "nwRelayOnly", 11) != 0 && agent_add_candidate_pair(agent, NULL, remote))]=]
        juice_agent "${juice_agent}")
    file(CONFIGURE OUTPUT "${noobwarrior_voice_juice_generated_dir}/agent.c"
        CONTENT "@juice_agent@" @ONLY)

    add_library(noobwarrior_voice_juice STATIC
        ${noobwarrior_libjuice_SOURCE_DIR}/src/addr.c
        ${noobwarrior_voice_juice_generated_dir}/agent.c
        ${noobwarrior_libjuice_SOURCE_DIR}/src/base64.c
        ${noobwarrior_libjuice_SOURCE_DIR}/src/conn.c
        ${noobwarrior_libjuice_SOURCE_DIR}/src/conn_mux.c
        ${noobwarrior_libjuice_SOURCE_DIR}/src/conn_poll.c
        ${noobwarrior_libjuice_SOURCE_DIR}/src/conn_thread.c
        ${noobwarrior_libjuice_SOURCE_DIR}/src/const_time.c
        ${noobwarrior_libjuice_SOURCE_DIR}/src/crc32.c
        ${noobwarrior_libjuice_SOURCE_DIR}/src/hash.c
        ${noobwarrior_libjuice_SOURCE_DIR}/src/hmac.c
        ${noobwarrior_libjuice_SOURCE_DIR}/src/ice.c
        ${noobwarrior_libjuice_SOURCE_DIR}/src/juice.c
        ${noobwarrior_libjuice_SOURCE_DIR}/src/log.c
        ${noobwarrior_libjuice_SOURCE_DIR}/src/random.c
        ${noobwarrior_voice_juice_server_source}
        ${noobwarrior_libjuice_SOURCE_DIR}/src/stun.c
        ${noobwarrior_libjuice_SOURCE_DIR}/src/tcp.c
        ${noobwarrior_libjuice_SOURCE_DIR}/src/timestamp.c
        ${noobwarrior_libjuice_SOURCE_DIR}/src/turn.c
        ${noobwarrior_libjuice_SOURCE_DIR}/src/udp.c
    )
    target_include_directories(noobwarrior_voice_juice
        PUBLIC ${noobwarrior_libjuice_SOURCE_DIR}/include
        PRIVATE
            ${noobwarrior_libjuice_SOURCE_DIR}/include/juice
            ${noobwarrior_libjuice_SOURCE_DIR}/src
    )
    target_compile_definitions(noobwarrior_voice_juice
        PUBLIC JUICE_STATIC
        PRIVATE
            WIN32_LEAN_AND_MEAN
            NOMINMAX
            _CRT_SECURE_NO_WARNINGS
            USE_NETTLE=0
            $<$<CONFIG:Release>:RELEASE=1>
    )
    target_link_libraries(noobwarrior_voice_juice PRIVATE
        Threads::Threads
        $<$<PLATFORM_ID:Windows>:ws2_32>
        $<$<PLATFORM_ID:Windows>:bcrypt>
    )
    set_property(TARGET noobwarrior_voice_juice PROPERTY
        POSITION_INDEPENDENT_CODE ON)
    set_property(TARGET noobwarrior_voice_juice PROPERTY C_STANDARD 11)
    if (MSVC)
        set_property(SOURCE "${noobwarrior_voice_juice_server_source}"
            APPEND PROPERTY COMPILE_OPTIONS
            "/FI${noobwarrior_voice_juice_compat_header}")
    else()
        set_property(SOURCE "${noobwarrior_voice_juice_server_source}"
            APPEND PROPERTY COMPILE_OPTIONS
            "-include" "${noobwarrior_voice_juice_compat_header}")
    endif()

    # libSRTP shares these cache switches with libzip, and its -Werror trips on MinGW.
    list(PREPEND CMAKE_MODULE_PATH "${CMAKE_CURRENT_LIST_DIR}/CMake")
    set(_noobwarrior_srtp_switches
        ENABLE_OPENSSL=ON ENABLE_MBEDTLS=OFF ENABLE_NSS=OFF ENABLE_WARNINGS_AS_ERRORS=OFF)
    foreach(_noobwarrior_switch IN LISTS _noobwarrior_srtp_switches)
        string(REPLACE "=" ";" _noobwarrior_switch "${_noobwarrior_switch}")
        list(GET _noobwarrior_switch 0 _noobwarrior_name)
        list(GET _noobwarrior_switch 1 _noobwarrior_value)
        if (DEFINED CACHE{${_noobwarrior_name}})
            set(_noobwarrior_saved_${_noobwarrior_name} "$CACHE{${_noobwarrior_name}}")
        else()
            unset(_noobwarrior_saved_${_noobwarrior_name})
        endif()
        set(${_noobwarrior_name} ${_noobwarrior_value} CACHE BOOL "" FORCE)
    endforeach()
    CPMAddPackage(
        NAME noobwarrior_libdatachannel
        GITHUB_REPOSITORY "paullouisageneau/libdatachannel"
        GIT_TAG "297244ec812b2afe65fb52d01a2d0e2e0f1dd4f1"
        GIT_SUBMODULES_RECURSE YES
        EXCLUDE_FROM_ALL YES
        OPTIONS
            "BUILD_SHARED_LIBS OFF"
            "BUILD_SHARED_DEPS_LIBS OFF"
            "USE_GNUTLS OFF"
            "USE_MBEDTLS OFF"
            "USE_NICE OFF"
            "PREFER_SYSTEM_LIB OFF"
            "USE_SYSTEM_JUICE ON"
            "USE_SYSTEM_SRTP OFF"
            "USE_SYSTEM_USRSCTP OFF"
            "USE_SYSTEM_PLOG OFF"
            "USE_SYSTEM_JSON OFF"
            "NO_WEBSOCKET OFF"
            "NO_MEDIA OFF"
            "NO_EXAMPLES ON"
            "NO_TESTS ON"
            "WARNINGS_AS_ERRORS OFF"
            "CAPI_STDCALL OFF"
            "RTC_UPDATE_VERSION_HEADER OFF"
    )
    foreach(_noobwarrior_switch IN LISTS _noobwarrior_srtp_switches)
        string(REGEX REPLACE "=.*" "" _noobwarrior_name "${_noobwarrior_switch}")
        if (DEFINED _noobwarrior_saved_${_noobwarrior_name})
            set(${_noobwarrior_name} "${_noobwarrior_saved_${_noobwarrior_name}}" CACHE BOOL "" FORCE)
        else()
            unset(${_noobwarrior_name} CACHE)
        endif()
    endforeach()
    if (NOT TARGET LibDataChannel::LibDataChannelStatic)
        message(FATAL_ERROR "Core: static libdatachannel target was not created")
    endif()
    # Pinned libdatachannel's src/configuration.cpp uses std::transform without including
    # <algorithm>, which fails on newer libc++ (e.g. MSYS2 CLANG64).
    if (NOT MSVC AND TARGET datachannel-static)
        target_compile_options(datachannel-static PRIVATE
            $<$<COMPILE_LANGUAGE:CXX>:SHELL:-include algorithm>)
    endif()
endif()
add_subdirectory(${PROJECT_SOURCE_DIR}/VoiceSfu ${CMAKE_CURRENT_BINARY_DIR}/VoiceSfu)

CPMAddPackage(
    URI "gh:libevent/libevent#a994a52"
    OPTIONS
    "EVENT__LIBRARY_TYPE STATIC"
    "EVENT__DISABLE_OPENSSL OFF"
    "EVENT__DISABLE_TESTS ON"
    "EVENT__DISABLE_REGRESS ON"
    "EVENT__DISABLE_SAMPLES ON"
)

# The shell's SSH server (LGPL-2.1). Android leaves it out: its bundled OpenSSL and stand-in
# pkg-config are only set up for what's already here, and nobody runs a server shell on a phone.
if (NOT ANDROID)
    CPMAddPackage(
        NAME libssh
        GIT_REPOSITORY "https://gitlab.com/libssh/libssh-mirror.git"
        GIT_TAG "libssh-0.12.2"
        OPTIONS
        "BUILD_SHARED_LIBS OFF"
        "WITH_SERVER ON"
        "WITH_GSSAPI OFF"
        "WITH_ZLIB OFF"
        "WITH_SFTP OFF"
        "WITH_PCAP OFF"
        "WITH_EXAMPLES OFF"
        "WITH_NACL OFF"
        "WITH_EXEC OFF"
        "WITH_SYMBOL_VERSIONING OFF"
        "WITH_DEBUG_CALLTRACE OFF"
        "UNIT_TESTING OFF"
        "CLIENT_TESTING OFF"
        "SERVER_TESTING OFF"
    )
endif()

CPMAddPackage(
    URI "gh:nih-at/libzip#e16526d"
    OPTIONS
    "BUILD_SHARED_LIBS OFF"
    "LIBZIP_DO_INSTALL OFF"
    "ENABLE_ZSTD OFF"
    "BUILD_TOOLS OFF"
    "BUILD_REGRESS OFF"
    "BUILD_EXAMPLES OFF"
    "BUILD_DOC OFF"
    "BUILD_OSSFUZZ OFF"
)

CPMAddPackage(
    URI "gh:zeux/pugixml#61c9448"
)

# Header-only texture decoding (PNG, JPEG, ...) for the place/avatar renderer.
CPMAddPackage(
    NAME stb
    GITHUB_REPOSITORY nothings/stb
    GIT_TAG 6b5799bae8a1fe3792691ef4b72ae26434c3e799
    DOWNLOAD_ONLY YES
)

CPMAddPackage(
    NAME draco
    GITHUB_REPOSITORY google/draco
    GIT_TAG 1.5.9
    OPTIONS
    "BUILD_SHARED_LIBS OFF"
    "DRACO_TESTS OFF"
    "DRACO_TRANSCODER_SUPPORTED OFF"
    "DRACO_GLTF OFF"
    "DRACO_UNITY_PLUGIN OFF"
    "DRACO_MAYA_PLUGIN OFF"
    "DRACO_WASM OFF"
    "DRACO_JS_GLUE OFF"
    "CMAKE_SKIP_INSTALL_RULES ON"
)

if (NOOBWARRIOR_LIBTYPE_STATIC)
    message(STATUS "Configured noobWarrior as a static library")
    add_library(NoobWarrior.Core STATIC)
else()
    message(STATUS "Configured noobWarrior as a shared library")
    add_library(NoobWarrior.Core SHARED)
endif()
set_target_properties(NoobWarrior.Core PROPERTIES
    OUTPUT_NAME "noobwarrior"
)
target_sources(NoobWarrior.Core PRIVATE
    Source/NoobWarrior.cpp
    Source/SystemStatus.cpp
    Source/noobwarrior_c.cpp
    Source/Console/Console.cpp
    Source/Console/ShellSession.cpp
    Source/Console/Command/Command.cpp
    Source/Console/Command/HelpCommand.cpp
    Source/Console/Command/ExitCommand.cpp
    Source/Console/Command/FuncCommand.cpp
    Source/Console/Command/LuaCommand.cpp
    Source/Console/Command/AccountCommand.cpp
    Source/Console/Command/DbCommand.cpp
    Source/Console/Command/ServerCommand.cpp
    Source/Shell/LineEditor.cpp
    Source/Shell/WebShell.cpp
    Source/Mcp/McpServer.cpp
    Source/Mcp/McpCoreTools.cpp
    Source/Chat/ChatHub.cpp
    Source/FileSystem/FileBrowser.cpp
    Source/TaskScheduler.cpp
    Source/Email/EmailSender.cpp
    Source/Console/Command/StudioCommand.cpp
    Source/SqlDb/SqlDb.cpp
    Source/SqlDb/Statement.cpp
    Source/EmuDb/EmuDb.cpp
    Source/EmuDb/EmuDbManager.cpp
    Source/EmuDb/WorkshopSanitizer.cpp
    Source/EmuDb/AssetEnricher.cpp
    Source/EmuDb/ContentImages.cpp
    Source/FileSystem/VirtualFileSystem.cpp
    Source/FileSystem/OverlayFileSystem.cpp
    Source/FileSystem/StdFileSystem.cpp
    Source/FileSystem/ZipFileSystem.cpp
    Source/FileSystem/EmuDbFileSystem.cpp
    Source/Keychain/Keychain.cpp
    Source/Keychain/EmuKeychain.cpp
    Source/Keychain/MasterKeychain.cpp
    Source/Keychain/RbxKeychain.cpp
    Source/Lua/LuaState.cpp
    Source/Lua/LuaScript.cpp
    Source/Lua/LuaSignal.cpp
    Source/Lua/Lhp.cpp
    Source/BaseRegistry.cpp
    Source/Registry.cpp
    Source/Language.cpp
    Source/Plugin.cpp
    Source/PluginStyle.cpp
    Source/PluginDataModel.cpp
    Source/PluginTreeMaterializer.cpp
    Source/PluginManager.cpp
    Source/PluginManifestCheck.cpp
    Source/PluginDatabaseUpgrade.cpp
    Source/Log.cpp
    Source/Date.cpp
    Source/Shell.cpp
    Source/Url.cpp
    Source/RccServiceManager.cpp
    Source/Engine.cpp
    Source/PeFile.cpp
    Source/ScriptSigning.cpp
    Source/Backup.cpp
    Source/HttpServer/Base/HttpServer.cpp
    Source/HttpServer/Base/Handler.cpp
    Source/HttpServer/Base/RootHandler.cpp
    Source/HttpServer/Base/TrafficRecorder.cpp
    Source/HttpServer/Base/TestHandler.cpp
    Source/HttpServer/Base/WasmClientHandler.cpp
    Source/HttpServer/Emulator/ServerEmulator.cpp
    Source/HttpServer/Emulator/EmulatorProxy.cpp
    Source/HttpServer/Emulator/VolunteerManager.cpp
    Source/HttpServer/Emulator/AuthUtil.cpp
    Source/HttpServer/Emulator/AuthInfoHandler.cpp
    Source/HttpServer/Emulator/ProcessPingHandler.cpp
    Source/HttpServer/Emulator/ServerConsole.cpp
    Source/HttpServer/Emulator/ServerConsoleHandler.cpp
    Source/HttpServer/Emulator/RccPlaceHandler.cpp
    Source/HttpServer/Emulator/StaticJsonHandler.cpp
    Source/HttpServer/Emulator/EmuIconHandler.cpp
    Source/HttpServer/Emulator/EmuDbGamesHandler.cpp
    Source/HttpServer/Emulator/CreateAccountHandler.cpp
    Source/HttpServer/Emulator/EmuLoginHandler.cpp
    Source/HttpServer/Emulator/EmuLogoutHandler.cpp
    Source/HttpServer/Emulator/LoginHandler.cpp
    Source/HttpServer/Emulator/RunningGameServersHandler.cpp
    Source/HttpServer/Emulator/EngineDownloadHandler.cpp
    Source/HttpServer/Emulator/TeleportAuthorizeHandler.cpp
    Source/Video/VideoTranscoder.cpp
    Source/HttpServer/Emulator/AssetHandler.cpp
    Source/HttpServer/Emulator/BuiltinPlaces.cpp
    Source/HttpServer/Emulator/OpenCloudAssetHandler.cpp
    Source/HttpServer/Emulator/MaterialTexture.cpp
    Source/HttpServer/Emulator/VideoHandler.cpp
    Source/HttpServer/Emulator/AssetBatchHandler.cpp
    Source/HttpServer/Emulator/AssetThumbnailJsonHandler.cpp
    Source/HttpServer/Emulator/ClientSettingsHandler.cpp
    Source/HttpServer/Emulator/AccessManagementHandler.cpp
    Source/HttpServer/Emulator/CatalogHandler.cpp
    Source/HttpServer/Emulator/FriendsHandler.cpp
    Source/HttpServer/Emulator/AppStubHandler.cpp
    Source/HttpServer/Emulator/ClientSettingsV2AndroidHandler.cpp
    Source/HttpServer/Emulator/ClientSettingsV2StudioHandler.cpp
    Source/HttpServer/Emulator/ClientSettingsV2DesktopHandler.cpp
    Source/HttpServer/Emulator/StudioEditHandler.cpp
    Source/HttpServer/Emulator/LegacyStudioHandler.cpp
    Source/HttpServer/Emulator/StudioOpenPlaceHandler.cpp
    Source/HttpServer/Emulator/NegotiateHandler.cpp
    Source/HttpServer/Emulator/PlaceLauncherHandler.cpp
    Source/HttpServer/Emulator/JoinScriptJsonHandler.cpp
    Source/HttpServer/Emulator/GameJoinHandler.cpp
    Source/HttpServer/Emulator/AuthTicketRedeemHandler.cpp
    Source/HttpServer/Emulator/AvatarFetchHandler.cpp
    Source/HttpServer/Emulator/AvatarOverrideHandler.cpp
    Source/HttpServer/Emulator/AppBehaviorsHandler.cpp
    Source/HttpServer/Emulator/AvatarHandler.cpp
    Source/HttpServer/Emulator/AvatarAppearance.cpp
    Source/HttpServer/Emulator/AvatarRulesHandler.cpp
    Source/HttpServer/Emulator/AppLaunchInfoHandler.cpp
    Source/HttpServer/Emulator/RolesHandler.cpp
    Source/HttpServer/Emulator/LocalesHandler.cpp
    Source/HttpServer/Emulator/GamesHandler.cpp
    Source/HttpServer/Emulator/GameStartInfoHandler.cpp
    Source/HttpServer/Emulator/UserChannelHandler.cpp
    Source/HttpServer/Emulator/UserProfilesHandler.cpp
    Source/HttpServer/Emulator/PlaceDetailsHandler.cpp
    Source/HttpServer/Emulator/PlaceUniverseHandler.cpp
    Source/HttpServer/Emulator/MarketplaceProductInfoHandler.cpp
    Source/HttpServer/Emulator/ToolboxServiceHandler.cpp
    Source/HttpServer/Emulator/IdeToolboxHandler.cpp
    Source/HttpServer/Emulator/DevelopHandler.cpp
    Source/HttpServer/Emulator/DataUploadHandler.cpp
    Source/HttpServer/Emulator/IdePublishHandler.cpp
    Source/HttpServer/Emulator/DataStorePersistenceHandler.cpp
    Source/HttpServer/Emulator/ThumbnailHandler.cpp
    Source/HttpServer/Emulator/AssetPermissionsHandler.cpp
    Source/HttpServer/Emulator/OmniRecHandler.cpp
    Source/HttpServer/Emulator/OmniSearchHandler.cpp
    Source/HttpServer/Emulator/GamesListHandler.cpp
    Source/HttpServer/Emulator/GamesSortsHandler.cpp
    Source/HttpServer/Emulator/OAuthDiscoveryHandler.cpp
    Source/HttpServer/Emulator/OAuthTokenHandler.cpp
    Source/HttpServer/Emulator/OAuthUserInfoHandler.cpp
    Source/HttpServer/Emulator/StudioLoginHandler.cpp
    Source/HttpServer/Emulator/ClientVersionStudioHandler.cpp
    Source/HttpServer/Emulator/StudioPbeHandler.cpp
    Source/HttpServer/Emulator/TelemetryHandler.cpp
    Source/HttpServer/Emulator/GuacBundlesStudioHandler.cpp
    Source/HttpServer/Emulator/UserModerationHandler.cpp
    Source/Net/LanDiscovery.cpp
    Source/Net/StunTurnServer.cpp
    Source/Net/TunnelRelayHub.cpp
    Source/Net/PeerTunnelHost.cpp
    Source/Net/PeerTunnelClient.cpp
    Source/HttpServer/Emulator/VoiceChatHandler.cpp
    Source/HttpServer/Emulator/SignalRCoreHandler.cpp
    Source/HttpServer/Emulator/LegacySignalRHandler.cpp
    Source/HttpServer/Emulator/VoiceCallHandler.cpp
    Source/HttpServer/Emulator/UniversalAppConfigStudioHandler.cpp
    Source/HttpServer/Emulator/MySettingsJsonHandler.cpp
    Source/HttpServer/Emulator/AuthenticatedUserHandler.cpp
    Source/HttpServer/Emulator/SessionCheckHandler.cpp
    Source/HttpServer/Emulator/GameDirectoryHandler.cpp
    Source/HttpServer/Emulator/AvatarSetHandler.cpp
    Source/HttpServer/Emulator/AvatarCatalogHandler.cpp
    Source/HttpServer/Emulator/AvatarThumbnailHandler.cpp
    Source/HttpServer/Emulator/RenderHandler.cpp
    Source/HttpServer/Emulator/LaunchTicketHandler.cpp
    Source/HttpServer/Emulator/CurrentUserHandler.cpp
    Source/HttpServer/Emulator/RequestAuthHandler.cpp
    Source/HttpServer/Emulator/GameIconHandler.cpp
    Source/HttpServer/Emulator/OAuthAuthorizeHandler.cpp
    Source/Roblox/DataType/BrickColor.cpp
    Source/Roblox/DataType/Color3.cpp
    Source/Roblox/FileFormat/RobloxFile.cpp
    Source/Roblox/FileFormat/StudioServerPlace.cpp
    Source/Roblox/FileFormat/StudioServerPlaceCache.cpp
    Source/Roblox/FileFormat/BinaryFormat/BinaryFileChunk.cpp
    Source/Roblox/FileFormat/BinaryFormat/BinaryRobloxFile.cpp
    Source/Roblox/FileFormat/BinaryFormat/BinaryFileReader.cpp
    Source/Roblox/FileFormat/BinaryFormat/BinaryFileWriter.cpp
    Source/Roblox/FileFormat/BinaryFormat/Chunks/INST.cpp
    Source/Roblox/FileFormat/BinaryFormat/Chunks/META.cpp
    Source/Roblox/FileFormat/BinaryFormat/Chunks/PRNT.cpp
    Source/Roblox/FileFormat/BinaryFormat/Chunks/PROP.cpp
    Source/Roblox/FileFormat/BinaryFormat/Chunks/SIGN.cpp
    Source/Roblox/FileFormat/BinaryFormat/Chunks/SSTR.cpp
    Source/Roblox/FileFormat/XmlFormat/XmlFileReader.cpp
    Source/Roblox/FileFormat/XmlFormat/XmlFileWriter.cpp
    Source/Roblox/FileFormat/XmlFormat/XmlRobloxFile.cpp
    Source/Roblox/FileFormat/Tree/RbxObject.cpp
    Source/Roblox/FileFormat/Tree/Instance.cpp
    Source/algorithm/base64.cpp
    Source/ScreenRecord.cpp
    Source/FileSystem/ArchiveDbFileSystem.cpp
)
# Place/avatar renderer. The OpenGL backend loads its context library at runtime on Linux and
# Android (libEGL), so only Windows links anything for it.
target_sources(NoobWarrior.Core PRIVATE
    Source/Render/Image.cpp
    Source/Render/Mesh.cpp
    Source/Render/Scene.cpp
    Source/Render/SoftwareBackend.cpp
    Source/Render/OpenGlBackend.cpp
    Source/Render/SceneBuilder.cpp
    Source/Render/Avatar.cpp
    Source/Render/Renderer.cpp
    Source/Render/RenderService.cpp
)
target_include_directories(NoobWarrior.Core PRIVATE ${stb_SOURCE_DIR} ${draco_SOURCE_DIR}/src ${draco_BINARY_DIR} ${CMAKE_BINARY_DIR})
target_link_libraries(NoobWarrior.Core PRIVATE draco::draco)
if (WIN32)
    target_link_libraries(NoobWarrior.Core PRIVATE opengl32 gdi32)
elseif (UNIX AND NOT APPLE)
    target_link_libraries(NoobWarrior.Core PRIVATE ${CMAKE_DL_LIBS})
endif()

# sol2 auto-detects a system Lua when one is installed. A Lua dev package adds
# lua.hpp and lauxlib.h to /usr/include, and those pull in the system lua.h, which
# redefines the Luau VM's types. Luau ships neither header, so SOL_LUAU pins sol2
# to Luau, SOL_NO_LUA_HPP skips the C++ wrapper, and Include/LuauCompat/lauxlib.h
# redirects the lauxlib probe to Luau's lualib.h.
target_include_directories(NoobWarrior.Core PUBLIC
    ${CMAKE_CURRENT_SOURCE_DIR}/Include
    ${CMAKE_CURRENT_SOURCE_DIR}/Include/LuauCompat)
target_compile_definitions(NoobWarrior.Core PUBLIC
    SOL_LUAU=1
    SOL_NO_LUA_HPP=1)

target_link_libraries(NoobWarrior.Core PUBLIC
    OpenSSL::SSL
    OpenSSL::Crypto
    zlibstatic
    libzstd_static
    lz4_static
    libcurl
    cpr::cpr
    sqlite3
    Luau.Compiler
    Luau.VM
    sol2
    nlohmann_json
    event_core
    event_extra
    event_openssl
    libzip::zip
    pugixml-static
)
if (TARGET NoobWarrior.VoiceSfu)
    target_sources(NoobWarrior.Core PRIVATE Source/Net/TunnelBridge.cpp)
    target_link_libraries(NoobWarrior.Core PRIVATE
        noobwarrior_voice_juice
        LibDataChannel::LibDataChannelStatic
        NoobWarrior.VoiceSfu
        $<$<PLATFORM_ID:Windows>:iphlpapi>)
    target_compile_definitions(NoobWarrior.Core PRIVATE
        NOOBWARRIOR_VOICE_TURN_RELAY=1
        NOOBWARRIOR_VOICE_SFU=1)
endif()
if (NOT ANDROID)
    target_sources(NoobWarrior.Core PRIVATE Source/Shell/SshServer.cpp)
    target_link_libraries(NoobWarrior.Core PRIVATE ssh)
    target_compile_definitions(NoobWarrior.Core PUBLIC NOOBWARRIOR_SSH_SERVER=1)
endif()
target_compile_features(NoobWarrior.Core PUBLIC cxx_std_23)

if(EXISTS "${CMAKE_CURRENT_SOURCE_DIR}/Include/NoobWarrior/Roblox/FileFormat/Generated/Classes.cpp")
    # this file is auto-generated. check if it exists so that we don't end up in a catch 22 where
    # we need the generator to work but cmake doesn't let us do it because this file doesn't exist yet
    target_sources(NoobWarrior.Core PRIVATE Include/NoobWarrior/Roblox/FileFormat/Generated/Classes.cpp)
    # Lets the rest of Core ask the API dump for class and property facts, while still building
    # when nobody has run the generator yet.
    target_compile_definitions(NoobWarrior.Core PUBLIC NOOBWARRIOR_HAVE_GENERATED_ROBLOX_API)
endif()

if (ANDROID)
    # TODO: replace with an Android Keystore-backed keychain (OsKeychainAndroid.cpp).
    target_sources(NoobWarrior.Core PRIVATE
        Source/Keychain/OsKeychainGeneric.cpp
        Source/JniBridge.cpp
        Source/JniEmuDbBridge.cpp
        Source/JniRobloxFileBridge.cpp)

    target_link_libraries(NoobWarrior.Core
        PRIVATE
            event_pthreads
            log
            android)
elseif (CMAKE_HOST_SYSTEM_NAME STREQUAL "Windows")
    target_sources(NoobWarrior.Core PRIVATE Source/Keychain/OsKeychainWin.cpp)

    target_link_libraries(NoobWarrior.Core
        PRIVATE
            crypt32)
elseif (CMAKE_HOST_SYSTEM_NAME STREQUAL "Darwin")
    target_sources(NoobWarrior.Core PRIVATE Source/Keychain/OsKeychainMac.cpp)

    find_library(COREFOUNDATION_LIBRARY CoreFoundation REQUIRED)
    find_library(SECURITY_LIBRARY Security REQUIRED)

    target_link_libraries(NoobWarrior.Core
        PRIVATE
            event_pthreads
            ${COREFOUNDATION_LIBRARY}
            ${SECURITY_LIBRARY})
elseif (CMAKE_HOST_SYSTEM_NAME STREQUAL "Linux")
    target_sources(NoobWarrior.Core PRIVATE Source/Keychain/OsKeychainLinux.cpp)

    find_package(PkgConfig REQUIRED)
    pkg_check_modules(GLIB2 IMPORTED_TARGET glib-2.0)
    pkg_check_modules(LIBSECRET IMPORTED_TARGET libsecret-1)

    target_link_libraries(NoobWarrior.Core
        PRIVATE
            event_pthreads
            PkgConfig::GLIB2
            PkgConfig::LIBSECRET)
else()
    target_sources(NoobWarrior.Core PRIVATE Source/Keychain/OsKeychainGeneric.cpp)
endif()

if (CMAKE_CXX_COMPILER_ID STREQUAL "GNU")
    target_link_libraries(NoobWarrior.Core PUBLIC -static-libgcc -static-libstdc++)
    target_compile_options(NoobWarrior.Core PUBLIC $<$<COMPILE_LANGUAGE:CXX>:-Wno-changes-meaning>)
endif()
