# The plug-in and iPlug2's VST3 wrapper on Linux, with a graphics platform that
# draws nothing. iPlug2 stops the build on Linux in three places; a copy of its
# sources is used here with those three lines replaced.
set(_iplug2_copy "${CMAKE_CURRENT_BINARY_DIR}/iPlug2")
file(COPY "${IPLUG2_DIR}/IPlug" "${IPLUG2_DIR}/IGraphics" DESTINATION "${_iplug2_copy}")

function(replace_error file pattern replacement)
  file(READ "${_iplug2_copy}/${file}" _text)
  string(FIND "${_text}" "${pattern}" _found)
  if(_found EQUAL -1)
    message(FATAL_ERROR "iPlug2 changed: '${pattern}' is no longer in ${file}")
  endif()
  string(REPLACE "${pattern}" "${replacement}" _text "${_text}")
  file(WRITE "${_iplug2_copy}/${file}" "${_text}")
endfunction()
replace_error(IPlug/IPlugTimer.h "#error NOT IMPLEMENTED" "#include \"IPlugTimerLinux.h\"")
replace_error(
  IGraphics/IGraphics.h
  "#error Either NO_IGRAPHICS or one and only one choice of graphics library must be defined!" "")
replace_error(
  IGraphics/IGraphics_include_in_plug_src.h "#error \"No OS defined!\""
  "IGraphics* MakeGraphics(IGEditorDelegate& d, int w, int h, int fps = 0, float scale = 1.F) { return new IGraphicsLinux(d, w, h, fps, scale); }")

set(_iplug "${_iplug2_copy}/IPlug")
set(_igraphics "${_iplug2_copy}/IGraphics")
set(_vst3 "${IPLUG2_DIR}/Dependencies/IPlug/VST3_SDK")

add_library(
  SineSodaPluginHarnessDeps STATIC
  ${_iplug}/VST3/IPlugVST3.cpp
  ${_iplug}/VST3/IPlugVST3_ProcessorBase.cpp
  ${_iplug}/IPlugAPIBase.cpp
  ${_iplug}/IPlugParameter.cpp
  ${_iplug}/IPlugPluginBase.cpp
  ${_iplug}/IPlugProcessor.cpp
  ${_igraphics}/IControl.cpp
  ${_igraphics}/IGraphics.cpp
  ${_igraphics}/IGraphicsEditorDelegate.cpp
  ${_igraphics}/Controls/IControls.cpp
  ${_igraphics}/Controls/IPopupMenuControl.cpp
  ${_igraphics}/Controls/ITextEntryControl.cpp
  ${_vst3}/base/source/baseiids.cpp
  ${_vst3}/base/source/fdebug.cpp
  ${_vst3}/base/source/fobject.cpp
  ${_vst3}/base/source/fstring.cpp
  ${_vst3}/base/source/timer.cpp
  ${_vst3}/base/source/updatehandler.cpp
  ${_vst3}/base/thread/source/flock.cpp
  ${_vst3}/pluginterfaces/base/conststringtable.cpp
  ${_vst3}/pluginterfaces/base/coreiids.cpp
  ${_vst3}/pluginterfaces/base/funknown.cpp
  ${_vst3}/pluginterfaces/base/ustring.cpp
  ${_vst3}/public.sdk/source/common/commoniids.cpp
  ${_vst3}/public.sdk/source/common/memorystream.cpp
  ${_vst3}/public.sdk/source/common/pluginview.cpp
  ${_vst3}/public.sdk/source/main/pluginfactory.cpp
  ${_vst3}/public.sdk/source/vst/hosting/parameterchanges.cpp
  ${_vst3}/public.sdk/source/vst/vstbus.cpp
  ${_vst3}/public.sdk/source/vst/vstcomponent.cpp
  ${_vst3}/public.sdk/source/vst/vstcomponentbase.cpp
  ${_vst3}/public.sdk/source/vst/vstinitiids.cpp
  ${_vst3}/public.sdk/source/vst/vstparameters.cpp
  ${_vst3}/public.sdk/source/vst/vstsinglecomponenteffect.cpp)
target_include_directories(
  SineSodaPluginHarnessDeps SYSTEM BEFORE
  PUBLIC
    ${CMAKE_CURRENT_SOURCE_DIR}
    ${PROJECT_SOURCE_DIR}
    ${_iplug}
    ${_iplug}/Extras
    ${_iplug}/VST3
    ${_igraphics}
    ${_igraphics}/Controls
    ${_igraphics}/Drawing
    ${_igraphics}/Extras
    ${_igraphics}/Platforms
    ${IPLUG2_DIR}/WDL
    ${IPLUG2_DIR}/Dependencies/IGraphics/NanoSVG/src
    ${IPLUG2_DIR}/Dependencies/IGraphics/STB
    ${_vst3})
target_compile_definitions(
  SineSodaPluginHarnessDeps
  PUBLIC
    VST3_API
    IPLUG_DSP=1
    IPLUG_EDITOR=1
    BUNDLE_ID=""
    APP_GROUP_ID=""
    FONT_DESCRIPTOR_TYPE=void*
    $<IF:$<CONFIG:Debug>,DEVELOPMENT,RELEASE>)
# IPlugLogger.h passes snprintf a size larger than its buffer. The text it writes
# fits, but glibc's fortify check stops the program anyway.
target_compile_options(
  SineSodaPluginHarnessDeps
  PUBLIC -w -fpermissive -U_FORTIFY_SOURCE -include ${CMAKE_CURRENT_SOURCE_DIR}/LinuxPrelude.h)
target_link_libraries(SineSodaPluginHarnessDeps PUBLIC SineSoda::DSP)

add_executable(
  SineSodaPluginTests
  ../TestMain.cpp
  TestPlugin.cpp
  ${PROJECT_SOURCE_DIR}/src/plugin/SineSoda.cpp
  ${PROJECT_SOURCE_DIR}/src/plugin/SpectrogramControl.cpp)
target_include_directories(SineSodaPluginTests PRIVATE ..)
# The tests look at a few private members instead of widening the plug-in's interface.
set_source_files_properties(TestPlugin.cpp PROPERTIES COMPILE_OPTIONS -fno-access-control)
target_link_libraries(SineSodaPluginTests PRIVATE SineSodaPluginHarnessDeps)
add_test(NAME SineSodaPluginTests COMMAND SineSodaPluginTests)
