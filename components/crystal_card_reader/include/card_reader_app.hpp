/* SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0 */
#pragma once

#include "crystal_app.hpp"

// Lifecycle entry point for the card reader migration. Hardware and access
// control services are added in subsequent phases.
class CardReaderApp final : public CrystalApp {
public:
    CardReaderApp();

protected:
    bool onCreate() override;
    bool onDestroy() override;
};
