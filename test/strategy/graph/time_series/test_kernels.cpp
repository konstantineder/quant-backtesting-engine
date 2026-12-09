#include "strategy/graph/time_series/lag.hpp"
#include "strategy/graph/time_series/sma.hpp"
#include "strategy/graph/time_series/rolling_std.hpp"
#include <gtest/gtest.h>
#include <cmath>
#include <limits>
#include <type_traits>
#include <vector>

TEST(LagKernelTest, ReferencePeriodsAndWarmup) {
    const std::vector<double> input{100,102,105,103,108};
    for (std::size_t periods : {1u,2u,5u}) {
        LagState state{LagConfig{periods}};
        for (std::size_t i=0;i<input.size();++i) {
            const auto result=update(state,input[i]);
            EXPECT_EQ(result.has_value(), i>=periods);
            if(result) EXPECT_DOUBLE_EQ(*result,input[i-periods]);
        }
    }
}
TEST(LagKernelTest, InvalidCurrentInputDoesNotHideValidPastValue) {
    LagState state{LagConfig{1}};
    EXPECT_FALSE(update(state,100));
    EXPECT_EQ(update(state,std::nullopt),Observation{100});
    EXPECT_FALSE(update(state,105));
    EXPECT_EQ(update(state,103),Observation{105});
}
TEST(LagKernelTest, RejectsZeroAndNonFiniteInputs) {
    EXPECT_THROW((void)LagState{LagConfig{0}},std::invalid_argument);
    LagState state{LagConfig{1}};
    EXPECT_THROW((void)update(state,std::numeric_limits<double>::quiet_NaN()),std::domain_error);
    EXPECT_TRUE(state.buffer.empty());
}

template<typename T> class RollingKernelTest: public ::testing::Test {};
using RollingStates=::testing::Types<SMAState,RollingStdState>;
TYPED_TEST_SUITE(RollingKernelTest,RollingStates);
namespace {
template<typename T> T makeRolling(std::size_t window) {
    if constexpr(std::is_same_v<T,SMAState>) return T{SMAConfig{window}};
    else return T{RollingStdConfig{window,0}};
}
}
TYPED_TEST(RollingKernelTest, WarmupMissingWindowAndRecovery) {
    auto state=makeRolling<TypeParam>(3);
    const std::vector<Observation> input{100,102,std::nullopt,106,108,110};
    for(std::size_t i=0;i<input.size();++i) {
        const auto result=update(state,input[i]);
        EXPECT_EQ(result.has_value(), i==5);
        if(result) {
            if constexpr(std::is_same_v<TypeParam,SMAState>) EXPECT_DOUBLE_EQ(*result,108);
            else EXPECT_NEAR(*result,std::sqrt(8.0/3),1e-12);
        }
    }
}
TYPED_TEST(RollingKernelTest, WindowOneConstantZeroAndIndependentStates) {
    auto first=makeRolling<TypeParam>(1);
    auto second=makeRolling<TypeParam>(2);
    EXPECT_FALSE(update(second,0));
    for(int i=0;i<5;++i) {
        EXPECT_EQ(update(first,0),Observation{0});
        EXPECT_EQ(update(second,0),Observation{0});
    }
    EXPECT_FALSE(update(first,std::nullopt));
    EXPECT_EQ(update(second,0),Observation{0});
}
TYPED_TEST(RollingKernelTest, InvalidConfigAndNonFiniteInput) {
    EXPECT_THROW((void)makeRolling<TypeParam>(0),std::invalid_argument);
    auto state=makeRolling<TypeParam>(2);
    for(double value:{std::numeric_limits<double>::infinity(),-std::numeric_limits<double>::infinity(),
                      std::numeric_limits<double>::quiet_NaN()}) {
        EXPECT_THROW((void)update(state,value),std::domain_error);
        EXPECT_TRUE(state.buffer.empty());
    }
}
TEST(SMAKernelTest, HandCalculatedNegativeValuesAndBufferWrap) {
    SMAState state{SMAConfig{2}};
    EXPECT_FALSE(update(state,-3));
    EXPECT_EQ(update(state,1),Observation{-1});
    EXPECT_EQ(update(state,-1),Observation{0});
    EXPECT_EQ(update(state,3),Observation{1});
}
TEST(SMAKernelTest, RecoversNonFiniteAggregateFromExistingBuffer) {
    SMAState state{SMAConfig{3}};
    (void)update(state,1);(void)update(state,2);
    state.sum=std::numeric_limits<long double>::infinity();
    EXPECT_EQ(update(state,3),Observation{2});
    EXPECT_EQ(update(state,4),Observation{3});
}
TEST(SMAKernelTest, LongSequenceMatchesReference) {
    SMAState state{SMAConfig{31}};
    std::vector<double> input;
    for(std::size_t i=0;i<12000;++i) {
        input.push_back(100+std::sin(i*.1)+i*.001);
        const auto result=update(state,input.back());
        if(i>=30) {
            long double sum=0;for(std::size_t j=i-30;j<=i;++j)sum+=input[j];
            ASSERT_TRUE(result);EXPECT_NEAR(*result,static_cast<double>(sum/31),1e-10);
        }
    }
}
TEST(RollingStdKernelTest, PopulationSampleAndInvalidDof) {
    EXPECT_THROW((void)(RollingStdState{RollingStdConfig{3,3}}),std::invalid_argument);
    EXPECT_THROW((void)(RollingStdState{RollingStdConfig{1,1}}),std::invalid_argument);
    for(std::size_t ddof:{0u,1u}) {
        RollingStdState state{RollingStdConfig{3,ddof}};
        EXPECT_FALSE(update(state,-3));EXPECT_FALSE(update(state,-1));
        const auto result=update(state,1);ASSERT_TRUE(result);
        EXPECT_NEAR(*result,std::sqrt(8.0/(3-ddof)),1e-12);
    }
}
TEST(RollingStdKernelTest, LongLargeOffsetSequenceMatchesOffsetTwoPassReference) {
    RollingStdState state{RollingStdConfig{31,1}};
    std::vector<double> input;
    for(std::size_t i=0;i<20000;++i) {
        input.push_back(1e12+std::sin(i*.17)*.25);
        const auto result=update(state,input.back());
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
TEST(RollingStdKernelTest, RecoversCorruptedMomentsAndAllMissingWindow) {
    RollingStdState state{RollingStdConfig{3,0}};
    (void)update(state,1);(void)update(state,2);
    state.m2=-1000;
    const auto result=update(state,3);ASSERT_TRUE(result);
    EXPECT_NEAR(*result,std::sqrt(2.0/3),1e-12);
    EXPECT_FALSE(update(state,std::nullopt));
    EXPECT_FALSE(update(state,std::nullopt));
    EXPECT_FALSE(update(state,std::nullopt));
    EXPECT_EQ(state.valid_count,0u);
    EXPECT_FALSE(update(state,5));EXPECT_FALSE(update(state,5));
    EXPECT_EQ(update(state,5),Observation{0});
}
TEST(RollingStdKernelTest, NonRepresentableResultStillThrows) {
    RollingStdState state{RollingStdConfig{2,1}};
    const auto max=std::numeric_limits<double>::max();
    (void)update(state,-max);
    EXPECT_THROW((void)update(state,max),std::overflow_error);
}

TEST(RollingStdKernelTest, TransitionToConstantWindowRecoversPositiveCancellationResidual) {
    RollingStdState state{RollingStdConfig{5}};
    for (double value : {100., 90., 88., 89., 95., 101., 110., 115., 113., 108., 102., 100., 99.}) {
        (void)update(state, value);
    }
    for (int i = 0; i < 5; ++i) (void)update(state, 100.0);
    const auto since_rebuild = state.updates_since_rebuild;
    for (int i = 0; i < 20; ++i) EXPECT_EQ(update(state, 100.0), Observation{0.0});
    EXPECT_EQ(state.updates_since_rebuild, since_rebuild + 20);
    // Recovery must recompute a small genuine variance rather than clamp it.
    RollingStdState small{RollingStdConfig{3}};
    (void)update(small, 100.0); (void)update(small, 101.0); (void)update(small, 100.0);
    (void)update(small, 100.0 + 1e-8);
    const auto value = update(small, 100.0);
    ASSERT_TRUE(value);
    EXPECT_GT(*value, 0.0);
    EXPECT_NEAR(*value, std::sqrt(2.0) * (100.0 + 1e-8 - 100.0) / 3.0, 1e-15);
}
