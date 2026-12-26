#ifndef FILE_OPERATIONS_H
#define FILE_OPERATIONS_H

#include <string>

#include "./gsg.h"

std::string load_file_content(std::string&);

// Decode source bytes for analysis. Python honors PEP 263 coding cookies and a
// UTF-8 BOM, and accepts the Python 3.15 syntax the pinned grammar lacks. Other
// languages require valid UTF-8. Throws std::runtime_error on failure.
std::string decode_source(const std::string& bytes, Language lang);

#endif
