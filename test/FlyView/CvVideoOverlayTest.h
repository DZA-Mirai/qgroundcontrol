#pragma once

#include "UnitTest.h"

class CvVideoOverlayTest : public UnitTest
{
    Q_OBJECT

private slots:
    void _historySelection();
    void _historyCapacity();
    void _cropAndOrientation();
    void _decodeObservation();
    void _presentationUpdates();
    void _searchHitPreservesObservation();
};
