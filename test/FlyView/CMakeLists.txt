# ============================================================================
# FlyView Tests
# Tests for FlyView QML support objects
# ============================================================================

target_sources(${CMAKE_PROJECT_NAME}
    PRIVATE
        CvManualEditorTest.cc
        CvManualEditorTest.h
        CvOperatorControllerTest.cc
        CvOperatorControllerTest.h
        CvVideoOverlayTest.cc
        CvVideoOverlayTest.h
        ProximityRadarValuesTest.cc
        ProximityRadarValuesTest.h
)

target_include_directories(${CMAKE_PROJECT_NAME} PRIVATE ${CMAKE_CURRENT_SOURCE_DIR})

add_qgc_test(CvManualEditorTest LABELS Unit
    ENV_MODIFICATION "QGC_CV_DRAW_MS=set:1800;QGC_CV_OPERATOR_DEMO=set:1;QGC_CV_DEMO_SOURCE_SIZE=unset:")
add_qgc_test(CvOperatorControllerTest LABELS Unit
    ENV_MODIFICATION "QGC_CV_MAVLINK_SOURCE=set:42:191;QGC_CV_OPERATOR=set:1;QGC_CV_OPERATOR_DEMO=unset:")
add_qgc_test(CvVideoOverlayTest LABELS Unit ENV_MODIFICATION "QGC_CV_MAVLINK_SOURCE=set:42:191")
add_qgc_test(ProximityRadarValuesTest LABELS Integration Vehicle)
