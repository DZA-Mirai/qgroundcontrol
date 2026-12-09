#pragma once

#include "UnitTest.h"

class CvManualEditorTest : public UnitTest
{
    Q_OBJECT

private slots:
    void _freezeSynchronizedFrame();
    void _releaseOnSourceChange();
    void _releaseOnDestruction();
    void _editInVisibleVideo();
    void _mouseAndTouch();
    void _firstGestureWithVideoOutput();
    void _demoPhases();
};
