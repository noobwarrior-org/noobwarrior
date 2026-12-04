# The including project provides nlohmann_json and LibDataChannel::LibDataChannelStatic.

if (TARGET NoobWarrior.VoiceSfu.Sdp)
    return()
endif()

add_library(NoobWarrior.VoiceSfu.Sdp STATIC
    Source/Sdp.cpp
)
target_include_directories(NoobWarrior.VoiceSfu.Sdp PUBLIC Include)
target_compile_features(NoobWarrior.VoiceSfu.Sdp PUBLIC cxx_std_20)
target_link_libraries(NoobWarrior.VoiceSfu.Sdp PUBLIC nlohmann_json)

if (TARGET LibDataChannel::LibDataChannelStatic)
    add_library(NoobWarrior.VoiceSfu STATIC
        Source/Sfu.cpp
    )
    target_link_libraries(NoobWarrior.VoiceSfu PUBLIC
        NoobWarrior.VoiceSfu.Sdp
        LibDataChannel::LibDataChannelStatic
    )
endif()

if (MSVC)
    foreach(_noobwarrior_voicesfu_target NoobWarrior.VoiceSfu.Sdp NoobWarrior.VoiceSfu)
        if (TARGET ${_noobwarrior_voicesfu_target})
            set_property(TARGET ${_noobwarrior_voicesfu_target} PROPERTY
                MSVC_RUNTIME_LIBRARY "MultiThreaded$<$<CONFIG:Debug>:Debug>")
        endif()
    endforeach()
endif()
