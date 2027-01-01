CPMAddPackage(
    URI "gh:google/googletest#77f6bd3"
)

add_executable(NoobWarrior.UnitTest)
target_sources(NoobWarrior.UnitTest PRIVATE
    main.cpp
    PluginDataModelTest.cpp
    PluginDatabaseTest.cpp
    PluginStyleTest.cpp
    PluginManifestCheckTest.cpp
    PluginPermissionTest.cpp
    BinaryFileIoTest.cpp
    BinaryFileChunkTest.cpp
    BinaryRobloxFileTest.cpp
    AppendBinaryModelTest.cpp
    AppendSemanticsTest.cpp
    BootstrapInjectionTest.cpp
    PluginMountingTest.cpp
    PluginPlanFidelityTest.cpp
    XmlPropertyTokensTest.cpp
    XmlRobloxFileTest.cpp
    ZipFileSystemTest.cpp
    WorkshopSanitizerTest.cpp
    ChunkTableTest.cpp
    INSTTest.cpp
    PRNTTest.cpp
    PROPTest.cpp
    StudioServerPlaceCacheTest.cpp
    MaterialTextureTest.cpp
    VoiceSfuSdpTest.cpp
    RenderTest.cpp
    EngineDownloadTest.cpp
)
if (TARGET NoobWarrior.VoiceSfu)
    target_sources(NoobWarrior.UnitTest PRIVATE VoiceSfuTest.cpp TunnelTest.cpp)
    target_link_libraries(NoobWarrior.UnitTest PUBLIC NoobWarrior.VoiceSfu)
endif()
target_link_libraries(NoobWarrior.UnitTest PUBLIC NoobWarrior.Core NoobWarrior.VoiceSfu.Sdp GTest::gtest)
target_include_directories(NoobWarrior.UnitTest PUBLIC ${CMAKE_CURRENT_SOURCE_DIR})
target_compile_features(NoobWarrior.UnitTest PUBLIC cxx_std_23)
