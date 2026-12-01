#include "core/page_problem.h"

#include <utility>

namespace sill {
namespace {

PageProblem Plain(const wchar_t* title, std::wstring text) {
  return {.title = title, .text = std::move(text), .certificate = false, .can_continue = false};
}

PageProblem Certificate(std::wstring why, bool can_continue) {
  return {.title = L"This connection is not private",
          .text = std::move(why) +
                  L" Someone may be trying to read what you send, such as passwords or messages.",
          .certificate = true,
          .can_continue = can_continue};
}

}  // namespace

PageProblem DescribeProblem(LoadError error, const std::wstring& host) {
  const std::wstring site = host.empty() ? std::wstring(L"the site") : host;
  switch (error) {
    case LoadError::kNoConnection:
      return Plain(L"There is no connection",
                   L"This PC does not seem to be connected to the internet.");
    case LoadError::kNameNotFound:
      return Plain(L"This site was not found",
                   L"There is nothing at " + site + L". The address may have a mistake.");
    case LoadError::kUnreachable:
      return Plain(L"This site does not answer",
                   L"The connection to " + site + L" was refused, or it cannot be reached.");
    case LoadError::kTimeout:
      return Plain(L"This site took too long", L"No answer came from " + site + L" in time.");
    case LoadError::kReset:
      return Plain(L"The connection was cut",
                   L"The connection to " + site + L" ended before the page came.");
    case LoadError::kBadAnswer:
      return Plain(L"This site sent nothing to show",
                   L"The answer of " + site + L" could not be understood, or was empty.");
    case LoadError::kRedirects:
      return Plain(L"This page goes in circles",
                   L"The page is sent from one address to another without end by " + site +
                       L". Clearing the data of sites may help.");
    case LoadError::kSignIn:
      return Plain(L"This page is not for everyone",
                   L"It is only shown to who signs in to " + site + L".");
    case LoadError::kMissing:
      return Plain(L"This page was not found",
                   L"There is no such page at " + site + L". The address may have a mistake.");
    case LoadError::kServer:
      return Plain(L"This site is not working",
                   L"What went wrong is at " + site + L". It may work later.");
    case LoadError::kCertificateName:
      return Certificate(L"What answered as " + site + L" has the certificate of another site.",
                         true);
    case LoadError::kCertificateDate:
      return Certificate(L"The certificate of " + site +
                             L" is out of date. The clock of this PC may also be wrong.",
                         true);
    case LoadError::kCertificateRevoked:
      return Certificate(L"The certificate of " + site + L" was cancelled by who gave it.", false);
    case LoadError::kCertificateOther:
      return Certificate(L"The certificate of " + site + L" cannot be trusted.", true);
    case LoadError::kOther:
      break;
  }
  return Plain(L"This page could not be opened", L"Something went wrong with " + site + L".");
}

}  // namespace sill
