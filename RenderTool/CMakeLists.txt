add_executable(NoobWarrior.RenderTool EXCLUDE_FROM_ALL main.cpp)
set_target_properties(NoobWarrior.RenderTool PROPERTIES OUTPUT_NAME "noobwarrior-render")
target_link_libraries(NoobWarrior.RenderTool PRIVATE NoobWarrior.Core)
target_compile_features(NoobWarrior.RenderTool PRIVATE cxx_std_23)
