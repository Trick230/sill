#include "core/page_problem.h"

#include "test.h"

using namespace sill;

TEST(ProblemsSayWhichSite) {
  const PageProblem problem = DescribeProblem(LoadError::kNameNotFound, L"a.example");
  CHECK(problem.text.find(L"a.example") != std::wstring::npos);
  CHECK(!problem.can_continue);
  CHECK(!DescribeProblem(LoadError::kOther, L"").text.empty());
}

TEST(OnlySomeCertificatesCanBeIgnored) {
  CHECK(DescribeProblem(LoadError::kCertificateDate, L"a").can_continue);
  CHECK(DescribeProblem(LoadError::kCertificateName, L"a").can_continue);
  CHECK(!DescribeProblem(LoadError::kCertificateRevoked, L"a").can_continue);
  CHECK(DescribeProblem(LoadError::kCertificateRevoked, L"a").certificate);
}
