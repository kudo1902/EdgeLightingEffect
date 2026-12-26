// I90: Sequence::Append refuses a stage that reaches the sequence. Never
// evaluates a refused (cyclic) sequence: that would not return. CPU only.

#include "animation/modulator.h"

#include <gtest/gtest.h>

#include <cmath>
#include <limits>
#include <memory>

using namespace EdgeLighting;

TEST(ModulatorCycleTest, SelfAppendIsRefused)
{
    auto a = std::make_shared<Sequence>();
    EXPECT_FALSE(a->Append(a, 1.0f));
}

TEST(ModulatorCycleTest, MutualPairIsRefusedOnTheSecondAppend)
{
    auto a = std::make_shared<Sequence>();
    auto b = std::make_shared<Sequence>();
    EXPECT_TRUE(a->Append(b, 1.0f));
    EXPECT_FALSE(b->Append(a, 1.0f));
}

TEST(ModulatorCycleTest, CycleThroughWrappersIsRefused)
{
    auto a = std::make_shared<Sequence>();
    auto m = std::make_shared<Multiplier>(std::make_shared<Constant>(2.0f), a);
    auto r = std::make_shared<Remap>(std::make_shared<Adder>(m, std::make_shared<Constant>(1.0f)), 0.0f, 1.0f);
    EXPECT_FALSE(a->Append(m, 1.0f));
    EXPECT_FALSE(a->Append(r, 1.0f));
}

TEST(ModulatorCycleTest, DiamondWithoutCycleIsAcceptedAndEvaluates)
{
    auto leaf = std::make_shared<Constant>(0.25f);
    auto seq = std::make_shared<Sequence>();
    EXPECT_TRUE(seq->Append(leaf, 1.0f));
    EXPECT_TRUE(seq->Append(leaf, 1.0f));
    auto inner = std::make_shared<Sequence>();
    EXPECT_TRUE(inner->Append(leaf, 1.0f));
    EXPECT_TRUE(seq->Append(inner, 1.0f));
    EXPECT_FLOAT_EQ(seq->Evaluate(0.5), 0.25f);
    EXPECT_FLOAT_EQ(seq->Evaluate(2.5), 0.25f);
}

TEST(ModulatorCycleTest, NullAndBadDurationAreRefusedAndAppendNothing)
{
    auto seq = std::make_shared<Sequence>();
    auto k = std::make_shared<Constant>(1.0f);
    EXPECT_FALSE(seq->Append(nullptr, 1.0f));
    EXPECT_FALSE(seq->Append(k, -1.0f));
    EXPECT_FALSE(seq->Append(k, std::numeric_limits<float>::quiet_NaN()));
    EXPECT_FALSE(seq->Append(k, std::numeric_limits<float>::infinity()));
    EXPECT_FLOAT_EQ(seq->Evaluate(0.5), 0.0f); // still empty
}

TEST(ModulatorCycleTest, AcceptedSequenceEvaluatesAsBefore)
{
    Sequence seq;
    ASSERT_TRUE(seq.Append(std::make_shared<Constant>(1.0f), 0.5f));
    ASSERT_TRUE(seq.Append(std::make_shared<Constant>(3.0f), 0.5f));
    EXPECT_FLOAT_EQ(seq.Evaluate(0.25), 1.0f);
    EXPECT_FLOAT_EQ(seq.Evaluate(0.75), 3.0f);
    EXPECT_FLOAT_EQ(seq.Evaluate(1.25), 1.0f); // loops
}

// I134: a composite built over nothing evaluates as if the missing input were
// neutral, instead of dereferencing null on the first frame.

TEST(ModulatorNullInputTest, AMissingFactorCountsAsOne)
{
    auto two = std::make_shared<Constant>(2.0f);
    EXPECT_FLOAT_EQ(Multiplier(two, nullptr).Evaluate(0.5), 2.0f);
    EXPECT_FLOAT_EQ(Multiplier(nullptr, two).Evaluate(0.5), 2.0f);
}

TEST(ModulatorNullInputTest, AMissingTermCountsAsZero)
{
    auto two = std::make_shared<Constant>(2.0f);
    EXPECT_FLOAT_EQ(Adder(two, nullptr).Evaluate(0.5), 2.0f);
    EXPECT_FLOAT_EQ(Adder(nullptr, two).Evaluate(0.5), 2.0f);
}

TEST(ModulatorNullInputTest, ARemapOfNothingHoldsItsMinimum)
{
    EXPECT_FLOAT_EQ(Remap(nullptr, 3.0f, 7.0f).Evaluate(0.5), 3.0f);
}

TEST(ModulatorNullInputTest, ACompositeWithAMissingInputIsStillWalked)
{
    auto seq = std::make_shared<Sequence>();
    auto m = std::make_shared<Multiplier>(nullptr, seq);
    EXPECT_FALSE(m->Reaches(nullptr));
    EXPECT_FALSE(seq->Append(m, 1.0f));
    EXPECT_TRUE(seq->Append(std::make_shared<Adder>(nullptr, nullptr), 1.0f));
}
