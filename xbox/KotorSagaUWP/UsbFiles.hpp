// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
#include "../../src/GameFiles.hpp"

namespace kotor::xbox {
// Only use the WinRT broker on MTA workers, including when re-opening an
// indexed texture on a different worker. No drive access at app startup.
class UsbApartment {
public:
    UsbApartment();
    ~UsbApartment();
    UsbApartment(const UsbApartment&)=delete;
    UsbApartment& operator=(const UsbApartment&)=delete;
};
saga::GameFiles usbGameFiles(unsigned game);
// Use on an MTA worker. An absent internal upload returns an empty catalog.
saga::GameFiles internalPrologueFiles();
#ifdef SAGA_USB_SMOKE
saga::GameFiles usbFixture(const std::vector<std::filesystem::path>& drives,unsigned game);
saga::GameFiles internalPrologueFixture(const std::filesystem::path& localState);
#endif
}
