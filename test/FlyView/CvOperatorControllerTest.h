#pragma once

#include "UnitTest.h"

class CvOperatorControllerTest : public UnitTest
{
    Q_OBJECT

private slots:
    void _stateWithoutVideo();
    void _requestWireAndOutcomes();
    void _modeGatesOverlay();
    void _manualEditorExchange();
    void _zonePresentation();
};
