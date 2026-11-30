#pragma once

#include <string>
#include <vector>

// Saved reader state of book files (position, stats, bookmarks, highlights) on delete and folder moves.
// Kept apart from BookActions.cpp so host tests can link it with storage stubs.
namespace BookActions {

bool isBookFile(const std::string& path);
// Clears the book's cache dir (progress, stats), bookmarks and highlights.
void clearFileMetadata(const std::string& fullPath);
// Removes the file, then clears its state; a failed remove keeps the state.
bool removeBookFile(const std::string& path);
// Book files under dirPath, at any depth.
void collectBookPaths(const std::string& dirPath, std::vector<std::string>& paths);
// A plain folder rename would leave these books' state under the old paths. A folder that cannot be
// fully read counts as holding a book.
bool folderHoldsBook(const std::string& dirPath);

}  // namespace BookActions
