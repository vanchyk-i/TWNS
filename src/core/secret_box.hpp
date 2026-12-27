#pragma once

#include <string>

/// Text only this console can read again. The keys come from the console's own
/// secret (the service "spl"), are never on the card and need no password. It protects a copy
/// of the file, not against other programs on the same console.
namespace twns::secret_box {

/// The text locked, as one line; empty when this console cannot do it (on a computer too).
std::string seal(const std::string& text);

bool isSealed(const std::string& text);

/// What was sealed; empty when it cannot be opened (another console, a damaged file).
std::string open(const std::string& sealed);

}  // namespace twns::secret_box
