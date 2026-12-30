// Writing files so that a crash, a power cut or a full disk never leaves half a file: the new text goes to
// "<file>.new" and takes the file's place in one step when it is complete. The one before stays as "<file>.bak".
#pragma once
#include <string>

namespace safe_file {

std::string temp_name(const std::string& path);
// "<path>.new", closed and complete, becomes `path`. (When nothing in it changed, the old file stays as it is.)
bool commit(const std::string& path);
void discard(const std::string& path);  // the new text was not complete
void remove_backup(const std::string& path);
// Brings the .bak back for saves in `dir` that are empty or not a save at all. Called once, at the start.
void recover_saves(const std::string& dir);

}  // namespace safe_file
