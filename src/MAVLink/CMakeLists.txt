# ============================================================================
# MAVLink Module
# MAVLink protocol implementation and communication handling
# ============================================================================

target_sources(
    ${CMAKE_PROJECT_NAME}
    PRIVATE CvObservations.cc
            CvObservations.h
            CvOperatorController.cc
            CvOperatorController.h
            ImageProtocolManager.cc
            ImageProtocolManager.h
            MAVLinkFTP.cc
            MAVLinkFTP.h
            MAVLinkLib.h
            MAVLinkMessageType.h
            MAVLinkStreamConfig.cc
            MAVLinkStreamConfig.h
            QGCMAVLink.cc
            QGCMAVLink.h
            QGCMAVLinkTypes.h
            StatusTextHandler.cc
            StatusTextHandler.h
            SysStatusSensorInfo.cc
            SysStatusSensorInfo.h
)

target_include_directories(${CMAKE_PROJECT_NAME} PRIVATE ${CMAKE_CURRENT_SOURCE_DIR})

# ============================================================================
# MAVLink Protocol Library Integration
# ============================================================================

message(STATUS "QGC: Building MAVLink")

CPMAddPackage(
    NAME mavlink
    GIT_REPOSITORY ${QGC_MAVLINK_GIT_REPO}
    GIT_TAG ${QGC_MAVLINK_GIT_TAG}
    EXCLUDE_FROM_ALL YES
    OPTIONS
        "MAVLINK_DIALECT ${QGC_MAVLINK_DIALECT}"
        "MAVLINK_VERSION ${QGC_MAVLINK_VERSION}"
    # mavgen embeds Python's salted hash() in MAVLINK_*_XML_HASH, making the
    # generated headers differ on every run; pin PYTHONHASHSEED for
    # deterministic output (keeps moccache/ccache effective).
    PATCHES mavlink-deterministic-mavgen.patch
)

qgc_require_cpm_added(mavlink)

set(MAVLINK_XML_DIR "${mavlink_SOURCE_DIR}/message_definitions/v1.0")
set(_mavlink_dialect "${QGC_MAVLINK_DIALECT}")
set(_mavlink_include "${mavlink_BINARY_DIR}/include/mavlink")
set(_mavlink_target mavlink)

if(QGC_MAVLINK_DIALECT STREQUAL "all" AND QGC_MAVLINK_VERSION STREQUAL "2.0")
    # mavgen resolves XML includes relative to the including file. Keep the pinned
    # upstream definitions and the local dialect together in the build tree.
    set(_mavlink_dialect qgc_cv)
    set(_dialect_dir "${CMAKE_CURRENT_BINARY_DIR}/cv-dialect")
    file(GLOB _upstream_xml CONFIGURE_DEPENDS "${MAVLINK_XML_DIR}/*.xml")
    set(MAVLINK_XML_DIR "${_dialect_dir}/xml")
    set(_dialect_xml "${MAVLINK_XML_DIR}/${_mavlink_dialect}.xml")
    configure_file("${CMAKE_CURRENT_SOURCE_DIR}/${_mavlink_dialect}.xml" "${_dialect_xml}" COPYONLY)
    set(_mavlink_xml_files "${_dialect_xml}")
    foreach(_xml IN LISTS _upstream_xml)
        get_filename_component(_name "${_xml}" NAME)
        configure_file("${_xml}" "${MAVLINK_XML_DIR}/${_name}" COPYONLY)
        list(APPEND _mavlink_xml_files "${MAVLINK_XML_DIR}/${_name}")
    endforeach()

    # Reuse the generator and its dependencies supplied by the upstream mavlink target.
    set(_mavgen ${CMAKE_COMMAND} -E env "PYTHONPATH=${mavlink_BINARY_DIR}/pip-dependencies"
                "PYTHONHASHSEED=0" "$<TARGET_FILE:Python3::Interpreter>" -m pymavlink.tools.mavgen
                --wire-protocol=2.0)
    set(_mavgen_dependencies mavlink "${mavlink_BINARY_DIR}/include/mavlink/all/mavlink.h" ${_mavlink_xml_files})
    set(_mavlink_target qgc_cv_mavlink_headers)
    set(_mavlink_include "${_dialect_dir}/include/mavlink")
    set(_mavlink_header "${_mavlink_include}/${_mavlink_dialect}/mavlink.h")
    add_custom_command(
        OUTPUT "${_mavlink_header}"
        COMMAND ${_mavgen} --lang=C --output "${_mavlink_include}" "${_dialect_xml}"
        DEPENDS ${_mavgen_dependencies}
        WORKING_DIRECTORY "${mavlink_SOURCE_DIR}"
        COMMENT "Generating MAVLink 2 C headers for qgc_cv"
        VERBATIM
    )
    add_custom_target(${_mavlink_target} DEPENDS "${_mavlink_header}")

    set(_python_dialect "${CMAKE_BINARY_DIR}/mavlink-python/${_mavlink_dialect}.py")
    add_custom_command(
        OUTPUT "${_python_dialect}"
        COMMAND ${CMAKE_COMMAND} -E make_directory "${CMAKE_BINARY_DIR}/mavlink-python"
        COMMAND ${_mavgen} --lang=Python3 --output "${_python_dialect}" "${_dialect_xml}"
        DEPENDS ${_mavgen_dependencies}
        WORKING_DIRECTORY "${mavlink_SOURCE_DIR}"
        COMMENT "Generating MAVLink 2 Python module for qgc_cv"
        VERBATIM
    )
    add_custom_target(qgc_cv_mavlink_python DEPENDS "${_python_dialect}")

    target_sources(${CMAKE_PROJECT_NAME} PRIVATE CvMavlinkTest.cc CvMavlinkTest.h)
    target_compile_definitions(${CMAKE_PROJECT_NAME} PRIVATE QGC_CV_MAVLINK_TEST)
endif()

add_dependencies(${CMAKE_PROJECT_NAME} ${_mavlink_target})
target_include_directories(${CMAKE_PROJECT_NAME}
                           PRIVATE "${_mavlink_include}" "${_mavlink_include}/${_mavlink_dialect}"
)

# Generate lightweight MAVLinkEnums.h (enum typedefs only, no message pack/unpack code)
# plus MAVLinkEnumsQml.{h,cc} exposing every enum via Q_NAMESPACE/Q_ENUM_NS for QML.
set(MAVLINK_ENUMS_H "${CMAKE_BINARY_DIR}/MAVLinkEnums.h")
set(MAVLINK_ENUMS_QML_H "${CMAKE_BINARY_DIR}/MAVLinkEnumsQml.h")
set(MAVLINK_ENUMS_QML_CC "${CMAKE_BINARY_DIR}/MAVLinkEnumsQml.cc")
set(MAVLINK_ENUMS_GENERATOR "${CMAKE_SOURCE_DIR}/tools/generators/mavlink_enums.py")
add_custom_command(
    OUTPUT "${MAVLINK_ENUMS_H}" "${MAVLINK_ENUMS_QML_H}" "${MAVLINK_ENUMS_QML_CC}"
    COMMAND Python3::Interpreter "${MAVLINK_ENUMS_GENERATOR}" "${_mavlink_include}"
            "${MAVLINK_ENUMS_H}" "${MAVLINK_ENUMS_QML_H}" "${MAVLINK_ENUMS_QML_CC}"
    DEPENDS ${_mavlink_target} ${_mavlink_header} "${MAVLINK_ENUMS_GENERATOR}"
    COMMENT "Generating MAVLinkEnums.h + MAVLinkEnumsQml.{h,cc}"
    VERBATIM
)
add_custom_target(mavlink_enums DEPENDS "${MAVLINK_ENUMS_H}" "${MAVLINK_ENUMS_QML_H}" "${MAVLINK_ENUMS_QML_CC}")
add_dependencies(${CMAKE_PROJECT_NAME} mavlink_enums)
# Ensure AUTOMOC runs after the generator
set_property(
    TARGET ${CMAKE_PROJECT_NAME}
    APPEND
    PROPERTY AUTOGEN_TARGET_DEPENDS mavlink_enums
)
target_include_directories(${CMAKE_PROJECT_NAME} PRIVATE "${CMAKE_BINARY_DIR}")

# Register the QML anchor files so AUTOMOC picks up Q_NAMESPACE + Q_ENUM_NS
set_source_files_properties("${MAVLINK_ENUMS_QML_H}" "${MAVLINK_ENUMS_QML_CC}" PROPERTIES GENERATED TRUE)
target_sources(${CMAKE_PROJECT_NAME} PRIVATE "${MAVLINK_ENUMS_QML_H}" "${MAVLINK_ENUMS_QML_CC}")

# Generate MAVLinkInstanceFields.h (message ID → instance field name mapping)
set(MAVLINK_INSTANCE_FIELDS_H "${CMAKE_BINARY_DIR}/MAVLinkInstanceFields.h")
set(MAVLINK_INSTANCE_FIELDS_GENERATOR "${CMAKE_SOURCE_DIR}/tools/generators/mavlink_instance_fields.py")
add_custom_command(
    OUTPUT "${MAVLINK_INSTANCE_FIELDS_H}"
    COMMAND Python3::Interpreter "${MAVLINK_INSTANCE_FIELDS_GENERATOR}"
            "${MAVLINK_XML_DIR}" "${_mavlink_dialect}" "${MAVLINK_INSTANCE_FIELDS_H}"
    DEPENDS ${_mavlink_target} ${_mavlink_xml_files} "${MAVLINK_INSTANCE_FIELDS_GENERATOR}"
    COMMENT "Generating MAVLinkInstanceFields.h"
    VERBATIM
)
add_custom_target(mavlink_instance_fields DEPENDS "${MAVLINK_INSTANCE_FIELDS_H}")
add_dependencies(${CMAKE_PROJECT_NAME} mavlink_instance_fields)

# Bundle the upstream component_metadata JSON schemas (referenced from the CPM dir, never
# vendored) so ComponentInformation validates metadata against the pinned QGC_MAVLINK_GIT_TAG.
set(MAVLINK_COMPONENT_METADATA_DIR "${mavlink_SOURCE_DIR}/component_metadata")
set(MAVLINK_SCHEMA_FILES
    "${MAVLINK_COMPONENT_METADATA_DIR}/parameter.schema.json"
    "${MAVLINK_COMPONENT_METADATA_DIR}/general.schema.json"
    "${MAVLINK_COMPONENT_METADATA_DIR}/actuators.schema.json"
    "${MAVLINK_COMPONENT_METADATA_DIR}/peripherals.schema.json"
    "${MAVLINK_COMPONENT_METADATA_DIR}/translation.schema.json"
)
qt_add_resources(${CMAKE_PROJECT_NAME} mavlink_component_metadata_schemas
    PREFIX "/json/component_metadata"
    BASE "${MAVLINK_COMPONENT_METADATA_DIR}"
    FILES ${MAVLINK_SCHEMA_FILES}
)

# ----------------------------------------------------------------------------
# LibEvents - MAVLink event handling
# ----------------------------------------------------------------------------
add_subdirectory(LibEvents)
add_subdirectory(Signing)
