#include "strategy/indicators/lag.hpp"
#include "strategy/indicators/sma.hpp"
#include "strategy/indicators/rolling_std.hpp"
#include <gtest/gtest.h>
#include <cmath>
#include <limits>
#include <type_traits>
#include <vector>

TEST(LagKernelTest, ReferencePeriodsAndWarmup) {
    const std::vector<double> input{100,102,105,103,108};
    for (std::size_t periods : {1u,2u,5u}) {
        indicators::Lag state{periods};
        for (std::size_t i=0;i<input.size();++i) {
            const auto result=state.update(input[i]);
            EXPECT_EQ(result.has_value(), i>=periods);
            if(result) EXPECT_DOUBLE_EQ(*result,input[i-periods]);
        }
    }
}
TEST(LagKernelTest, InvalidCurrentInputDoesNotHideValidPastValue) {
    indicators::Lag state{1};
    EXPECT_FALSE(state.update(100));
    EXPECT_EQ(state.update(std::nullopt),Observation{100});
    EXPECT_FALSE(state.update(105));
    EXPECT_EQ(state.update(103),Observation{105});
}
TEST(LagKernelTest, RejectsZeroAndNonFiniteInputs) {
    EXPECT_THROW((void)indicators::Lag{0},std::invalid_argument);
    indicators::Lag state{1};
    EXPECT_THROW((void)state.update(std::numeric_limits<double>::quiet_NaN()),std::domain_error);
    EXPECT_FALSE(state.ready());
}

template<typename T> class RollingKernelTest: public ::testing::Test {};
using RollingStates=::testing::Types<indicators::SMA,indicators::RollingStd>;
TYPED_TEST_SUITE(RollingKernelTest,RollingStates);
namespace {
template<typename T> T makeRolling(std::size_t window) {
    if constexpr(std::is_same_v<T,indicators::SMA>) return T{window};
    else return T{window,0};
}
}
TYPED_TEST(RollingKernelTest, WarmupMissingWindowAndRecovery) {
    auto state=makeRolling<TypeParam>(3);
    const std::vector<Observation> input{100,102,std::nullopt,106,108,110};
    for(std::size_t i=0;i<input.size();++i) {
        const auto result=state.update(input[i]);
        EXPECT_EQ(result.has_value(), i==5);
        if(result) {
            if constexpr(std::is_same_v<TypeParam,indicators::SMA>) EXPECT_DOUBLE_EQ(*result,108);
            else EXPECT_NEAR(*result,std::sqrt(8.0/3),1e-12);
        }
    }
}
TYPED_TEST(RollingKernelTest, WindowOneConstantZeroAndIndependentStates) {
    auto first=makeRolling<TypeParam>(1);
    auto second=makeRolling<TypeParam>(2);
    EXPECT_FALSE(second.update(0));
    for(int i=0;i<5;++i) {
        EXPECT_EQ(first.update(0),Observation{0});
        EXPECT_EQ(second.update(0),Observation{0});
    }
    EXPECT_FALSE(first.update(std::nullopt));
    EXPECT_EQ(second.update(0),Observation{0});
}
TYPED_TEST(RollingKernelTest, InvalidConfigAndNonFiniteInput) {
    EXPECT_THROW((void)makeRolling<TypeParam>(0),std::invalid_argument);
    auto state=makeRolling<TypeParam>(2);
    for(double value:{std::numeric_limits<double>::infinity(),-std::numeric_limits<double>::infinity(),
                      std::numeric_limits<double>::quiet_NaN()}) {
        EXPECT_THROW((void)state.update(value),std::domain_error);
        EXPECT_FALSE(state.ready());
    }
}
TEST(SMAKernelTest, HandCalculatedNegativeValuesAndBufferWrap) {
    indicators::SMA state{2};
    EXPECT_FALSE(state.update(-3));
    EXPECT_EQ(state.update(1),Observation{-1});
    EXPECT_EQ(state.update(-1),Observation{0});
    EXPECT_EQ(state.update(3),Observation{1});
}
TEST(SMAKernelTest, RejectedInputLeavesExistingWindowUnchanged) {
    indicators::SMA state{3};
    (void)state.update(1);(void)state.update(2);
    EXPECT_THROW((void)state.update(std::numeric_limits<double>::infinity()), std::domain_error);
    EXPECT_EQ(state.update(3),Observation{2});
    EXPECT_EQ(state.update(4),Observation{3});
}
TEST(SMAKernelTest, LongSequenceMatchesReference) {
    indicators::SMA state{31};
    std::vector<double> input;
    for(std::size_t i=0;i<12000;++i) {
        input.push_back(100+std::sin(i*.1)+i*.001);
        const auto result=state.update(input.back());
        if(i>=30) {
            long double sum=0;for(std::size_t j=i-30;j<=i;++j)sum+=input[j];
            ASSERT_TRUE(result);EXPECT_NEAR(*result,static_cast<double>(sum/31),1e-10);
        }
    }
}
TEST(RollingStdKernelTest, PopulationSampleAndInvalidDof) {
    EXPECT_THROW((void)(indicators::RollingStd{3,3}),std::invalid_argument);
    EXPECT_THROW((void)(indicators::RollingStd{1,1}),std::invalid_argument);
    for(std::size_t ddof:{0u,1u}) {
        indicators::RollingStd state{3,ddof};
        EXPECT_FALSE(state.update(-3));EXPECT_FALSE(state.update(-1));
        const auto result=state.update(1);ASSERT_TRUE(result);
        EXPECT_NEAR(*result,std::sqrt(8.0/(3-ddof)),1e-12);
    }
}
TEST(RollingStdKernelTest, LongLargeOffsetSequenceMatchesOffsetTwoPassReference) {
    indicators::RollingStd state{31,1};
    std::vector<double> input;
    for(std::size_t i=0;i<20000;++i) {
        input.push_back(1e12+std::sin(i*.17)*.25);
        const auto result=state.update(input.back());
        if(i>=30) {
            const long double origin=input[i-30];
            long double mean=0,m2=0;
            for(std::size_t j=i-30;j<=i;++j)mean+=static_cast<long double>(input[j])-origin;
            mean/=31;
            for(std::size_t j=i-30;j<=i;++j) {
                const auto delta=(static_cast<long double>(input[j])-origin)-mean;m2+=delta*delta;
            }
            ASSERT_TRUE(result);EXPECT_NEAR(*result,static_cast<double>(std::sqrt(m2/30)),1e-9);
        }
    }
}
TEST(RollingStdKernelTest, RejectedInputAndAllMissingWindowRecovery) {
    indicators::RollingStd state{3,0};
    (void)state.update(1);(void)state.update(2);
    EXPECT_THROW((void)state.update(std::numeric_limits<double>::quiet_NaN()), std::domain_error);
    const auto result=state.update(3);ASSERT_TRUE(result);
    EXPECT_NEAR(*result,std::sqrt(2.0/3),1e-12);
    EXPECT_FALSE(state.update(std::nullopt));
    EXPECT_FALSE(state.update(std::nullopt));
    EXPECT_FALSE(state.update(std::nullopt));
    EXPECT_FALSE(state.ready());
    EXPECT_FALSE(state.update(5));EXPECT_FALSE(state.update(5));
    EXPECT_EQ(state.update(5),Observation{0});
}
TEST(RollingStdKernelTest, NonRepresentableResultStillThrows) {
    indicators::RollingStd state{2,1};
    const auto max=std::numeric_limits<double>::max();
    (void)state.update(-max);
    EXPECT_THROW((void)state.update(max),std::overflow_error);
}

TEST(RollingStdKernelTest, TransitionToConstantWindowRecoversPositiveCancellationResidual) {
    indicators::RollingStd state{5};
    for (double value : {100., 90., 88., 89., 95., 101., 110., 115., 113., 108., 102., 100., 99.}) {
        (void)state.update(value);
    }
    for (int i = 0; i < 5; ++i) (void)state.update(100.0);
    for (int i = 0; i < 20; ++i) EXPECT_EQ(state.update(100.0), Observation{0.0});
    // Recovery must recompute a small genuine variance rather than clamp it.
    indicators::RollingStd small{3};
    (void)small.update(100.0); (void)small.update(101.0); (void)small.update(100.0);
    (void)small.update(100.0 + 1e-8);
    const auto value = small.update(100.0);
    ASSERT_TRUE(value);
    EXPECT_GT(*value, 0.0);
    EXPECT_NEAR(*value, std::sqrt(2.0) * (100.0 + 1e-8 - 100.0) / 3.0, 1e-15);
}
