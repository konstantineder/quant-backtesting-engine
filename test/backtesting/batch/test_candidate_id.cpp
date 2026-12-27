#include "backtesting/batch/candidate_id.hpp"

#include <gtest/gtest.h>
#include <string>
#include <unordered_set>

TEST(CandidateIdTest, RejectsEmptyIdentity) {
    EXPECT_THROW((void)CandidateId{""}, std::invalid_argument);
}

TEST(CandidateIdTest, PreservesCallerAssignedIdentityAndOwnsItsStorage) {
    std::string source = "grid/window=20/entry=2.0";
    const CandidateId id{source};
    source.clear();
    EXPECT_EQ(id.value(), "grid/window=20/entry=2.0");
    EXPECT_EQ(id, CandidateId{"grid/window=20/entry=2.0"});
    EXPECT_NE(id, CandidateId{"grid/window=50/entry=2.0"});
}

TEST(CandidateIdTest, HashSupportsDuplicateDetectionWithoutChangingIdentity) {
    std::unordered_set<CandidateId> ids;
    EXPECT_TRUE(ids.emplace("candidate-0042").second);
    EXPECT_FALSE(ids.emplace("candidate-0042").second);
    EXPECT_TRUE(ids.emplace("candidate-0043").second);
    EXPECT_EQ(ids.size(), 2u);
}
