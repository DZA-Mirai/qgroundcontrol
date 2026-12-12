#pragma once

#include "UnitTest.h"

class CvOperatorControllerTest : public UnitTest
{
    Q_OBJECT

private slots:
    void _classSelection();
    void _detectionGroupRequests();
    void _detectionGroupSync();
    void _detectionGroupTimeout();
    void _stateWithoutVideo();
    void _requestWireAndOutcomes();
    void _feedbackPresentation();
    void _modeGatesOverlay();
    void _manualEditorExchange();
    void _editorContextLoss_data();
    void _editorContextLoss();
    void _zonePresentation();
};
