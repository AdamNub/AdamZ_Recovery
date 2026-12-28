#pragma once

#include "adamz/device/device_identity_verifier.h"

namespace adamz::device {

// Android/Bionic implementation backed by the system property area.
// This translation unit is Android-only and is not part of host CMake builds.
class BionicSystemPropertyReader final : public IAndroidSystemPropertyReader {
public:
    core::Result<std::string> ReadProperty(const std::string& name) override;
};

}  // namespace adamz::device
