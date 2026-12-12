#include "save.hpp"

namespace nd {

void register_save() {
  // TODO(T0.9): координатор сериализации, FrozenSnapshot и IO-поток появятся
  // в M5 (ADR-0010).
}

void SaveWriter::write(const SaveHeader& header, const FrozenSnapshot& snapshot) {
  (void)header;
  (void)snapshot;
}

void SaveWriter::flush_async(std::filesystem::path path) {
  (void)path;
}

} // namespace nd
