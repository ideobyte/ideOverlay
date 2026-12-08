// ideOverlay shim for Intel's Exception.h: a plain std::exception with a message, without
// stack-trace capture or PresentMon API status codes.
#pragma once
#include <exception>
#include <optional>
#include <string>
#include <utility>

#include "str/String.h"

namespace pmon::util {

class Exception : public std::exception {
public:
    Exception() noexcept = default;
    Exception(std::string msg) noexcept : note_(std::move(msg)) {}
    const char* what() const noexcept override { return note_.c_str(); }
    const std::string& GetNote() const { return note_; }

private:
    std::string note_;
};

template <class E = Exception, typename... R>
auto Except(R&&... args) {
    return E{std::forward<R>(args)...};
}

inline std::pair<std::string, std::optional<int>> ReportException(std::string note = {},
                                                                  std::exception_ptr = {}) noexcept {
    return {std::move(note), std::nullopt};
}

#define PM_DEFINE_EX_FROM(base, name) class name : public base { public: using base::base; }
#define PM_DEFINE_EX(name) class name : public ::pmon::util::Exception { public: using Exception::Exception; }
#define pmquell(stat) try { stat; } catch (...) {}

}  // namespace pmon::util