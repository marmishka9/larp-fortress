#include "save.hpp"

namespace nd {

// T0.9 stub, переписан под контракт v0.1. Координатор появится в M5 (ADR-0010).
struct SaveWriter::Impl {};

SaveWriter::~SaveWriter() {
  delete impl;
}

SaveWriter::SaveWriter(SaveWriter&& other) noexcept : impl(other.impl) {
  other.impl = nullptr;
}

SaveWriter& SaveWriter::operator=(SaveWriter&& other) noexcept {
  if (this != &other) {
    delete impl;
    impl = other.impl;
    other.impl = nullptr;
  }
  return *this;
}

SaveStatus SaveWriter::write(const SaveHeader& header, const FrozenSnapshot& snapshot) {
  (void)header;
  (void)snapshot;
  return SaveStatus::NotReady;
}

bool SaveWriter::busy() const noexcept {
  return false;
}

void SaveWriter::flush_async(std::filesystem::path path) {
  (void)path;
}

void register_save() {
  // TODO(M5): координатор сериализации, FrozenSnapshot и IO-поток.
}

} // namespace nd
