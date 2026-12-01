// Why a page could not be shown, as it is told to the user.
#pragma once

#include <string>

namespace sill {

struct PageProblem {
  std::wstring title;
  std::wstring text;
  bool certificate = false;
  bool can_continue = false;  // if the user takes the risk
};

// What the engine said.
enum class LoadError {
  kOther,
  kNoConnection,
  kNameNotFound,
  kUnreachable,
  kTimeout,
  kReset,
  kBadAnswer,
  kRedirects,
  kSignIn,
  kMissing,
  kServer,
  kCertificateName,
  kCertificateDate,
  kCertificateRevoked,
  kCertificateOther,
};

PageProblem DescribeProblem(LoadError error, const std::wstring& host);

}  // namespace sill
