// This file is part of Hali
//
// Copyright(C) 2026 Chris Warren-Smith.
//
// This program is distributed under the terms of the GPL v2.0
// Download the GNU Public License (GPL) from www.gnu.org
//

#ifndef FILE_H
#define FILE_H

#include <string>

#include "core/agent_utils.h"

void set_sandbox_root(const std::string &root);
std::string format_session_md(const std::vector<std::string> &lines);
std::string tool_append(const std::string &path, const std::string &data);
std::string tool_patch(const std::string& filename, const std::string& patch_str);
std::string tool_patch_validate(const std::string& filename, const std::string& patch_str);
std::string tool_write(const std::string &path, const std::string &data);
std::string tool_write_backup(const std::string &backup_path, const std::string &path);
std::string tool_move(const std::string &src, const std::string &dst);
std::string tool_write_validate(const std::string &path, const std::string &data,
                                int size_warn = 1000);
std::string read_file(const std::string &path);
std::string read_file_range(const std::string &path, int start_line, int end_line);

std::string make_dir(const std::string &path);
std::string list_dir(const std::string &path);
std::string list_dir(const std::string &path, const ListFlags &flags);

#endif