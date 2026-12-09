/* -*- mode: c++; tab-width: 4; indent-tabs-mode: nil; c-basic-offset: 4 -*- */

/*
 Copyright (C) 2026 Abdelmalik Berrada

 This file is part of QuantLib, a free-software/open-source library
 for financial quantitative analysts and developers - http://quantlib.org/

 QuantLib is free software: you can redistribute it and/or modify it
 under the terms of the QuantLib license.  You should have received a
 copy of the license along with this program; if not, please email
 <quantlib-dev@lists.sf.net>. The license is also available online at
 <https://www.quantlib.org/license.shtml>.

 This program is distributed in the hope that it will be useful, but WITHOUT
 ANY WARRANTY; without even the implied warranty of MERCHANTABILITY or FITNESS
 FOR A PARTICULAR PURPOSE.  See the license for more details.
*/

#include "toplevelfixture.hpp"
#include "utilities.hpp"
#include <ql/experimental/risk/bettersabrfuturesoptionhedge.hpp>
#include <limits>

using namespace QuantLib;

BOOST_FIXTURE_TEST_SUITE(QuantLibTests, TopLevelFixture)
BOOST_AUTO_TEST_SUITE(BetterSabrFuturesOptionHedgeTests)

using Hedge = BetterSabrFuturesOptionHedge;

// Independent, centred U and V with second moments 4 and 1. T = -0.5 U - V.
Hedge::Candidate offsettingCashFlows() {
    return {1, 0.5, 1.0, 0.5, 0.0, {1.0},
            {2.0, 4.0, 1.0, -2.0, -1.0, 0.0, 0.0, 0.0, 0.0}};
}

BOOST_AUTO_TEST_CASE(testReferenceHoldings) {
    BOOST_TEST_MESSAGE("Testing the Better-SABR entry decision against reference holdings...");

    std::vector<Hedge::Candidate> candidates = {
        { 1,  0.4, 0.8,  0.6, 2.0,  {1.0,  0.25, 0.5},
          {9.0, 4.0, 5.0, -2.0, -3.0, 1.0, 0.4, 0.7, 0.3}},
        {-1, -0.9, 0.7, -0.4, 0.25, {1.0, -0.5,  0.25},
          {9.0, 4.0, 5.0,  2.0, -5.0, -1.0, 0.4, 0.8, 0.3}},
        { 1,  0.2, 0.5,  0.2, 1.1,  {1.0,  0.75, -0.5},
          {9.0, 4.0, 5.0, -1.0, -2.0, 0.6, 0.4, 0.4, 0.15}}
    };
    auto result = Hedge::calculate(candidates, 0, 4.0, {0.2, -0.5, 0.1}, {0.1, 0.8, -0.2});
    // txo10.forward.holdings, Better-SABR 0.10.0, on the three synthetic candidates above.
    BOOST_CHECK_EQUAL(result.optionIndex, 1U);
    QL_CHECK_SMALL(result.shortFutures - (-0.63102008506616247), 1e-12);
    QL_CHECK_SMALL(result.shortOptions - 0.48717863894139879, 1e-12);
}

BOOST_AUTO_TEST_CASE(testPositionUnitsAndConstraints) {
    BOOST_TEST_MESSAGE("Testing hedge units, position limits and the futures direction...");

    auto c = offsettingCashFlows();
    auto hedge = Hedge::calculate({c}, 0, 1.0, {0.0}, {0.0});
    QL_CHECK_SMALL(hedge.shortFutures * 50.0 / 200.0 - 0.125, 1e-12);
    QL_CHECK_SMALL(hedge.shortOptions - 1.0, 1e-12);

    // The projected option change enters the delta offset before the two hedges are blended.
    hedge = Hedge::calculate({c}, 0, 1.0, {0.0}, {5.0});
    QL_CHECK_SMALL(hedge.shortFutures - 0.175, 1e-12);
    QL_CHECK_SMALL(hedge.shortOptions - 1.65, 1e-12);

    c.futuresDirection = 0;
    hedge = Hedge::calculate({c}, 0, 1.0, {1.0}, {0.0});
    QL_CHECK_SMALL(hedge.shortFutures, 1e-12);
    QL_CHECK_SMALL(hedge.shortOptions - 1.0, 1e-12);

    // Both unconstrained optima lie beyond the admissible rectangle.
    c = {1, 3.0, 2.0, 0.0, 0.0, {1.0}, {73, 1, 1, -8, -3, 0, 0, 0, 0}};
    hedge = Hedge::calculate({c}, 0, 1.0, {10.0}, {10.0});
    QL_CHECK_SMALL(hedge.shortFutures - 3.0, 1e-12);
    QL_CHECK_SMALL(hedge.shortOptions - 2.0, 1e-12);
    c = {-1, -3.0, 0.0, 0.0, 0.0, {1.0}, {73, 1, 1, 8, 3, 0, 0, 0, 0}};
    hedge = Hedge::calculate({c}, 0, 1.0, {-10.0}, {-10.0});
    QL_CHECK_SMALL(hedge.shortFutures + 3.0, 1e-12);
    QL_CHECK_SMALL(hedge.shortOptions, 1e-12);
}

BOOST_AUTO_TEST_CASE(testCandidateSelection) {
    BOOST_TEST_MESSAGE("Testing the preference penalty and ties between hedge options...");

    std::vector<Hedge::Candidate> candidates(3, offsettingCashFlows());
    auto select = [&]() { return Hedge::calculate(candidates, 2, 1.0, {0.0}, {0.0}).optionIndex; };
    BOOST_CHECK_EQUAL(select(), 2U);
    candidates[2].priorRisk = 1.0;
    BOOST_CHECK_EQUAL(select(), 0U);
    candidates[0].priorRisk = 0.5;
    BOOST_CHECK_EQUAL(select(), 1U);
}

BOOST_AUTO_TEST_CASE(testInvalidInputs) {
    BOOST_TEST_MESSAGE("Testing invalid Better-SABR inputs...");

    auto c = offsettingCashFlows();
    BOOST_CHECK_THROW(Hedge::calculate({}, 0, 1.0, {0.0}, {0.0}), Error);
    BOOST_CHECK_THROW(Hedge::calculate({c}, 1, 1.0, {0.0}, {0.0}), Error);
    BOOST_CHECK_THROW(Hedge::calculate({c}, 0, 0.0, {0.0}, {0.0}), Error);
    BOOST_CHECK_THROW(Hedge::calculate({c}, 0, 1.0, {0.0, 1.0}, {0.0}), Error);
    BOOST_CHECK_THROW(Hedge::calculate({c}, 0, 1.0, {}, {}), Error);
    c.futuresDirection = 2;
    BOOST_CHECK_THROW(Hedge::calculate({c}, 0, 1.0, {0.0}, {0.0}), Error);
    c = offsettingCashFlows();
    c.moments.optionQuoteVariance = -1.0;
    BOOST_CHECK_THROW(Hedge::calculate({c}, 0, 1.0, {0.0}, {0.0}), Error);
    c = offsettingCashFlows();
    c.features[0] = std::numeric_limits<Real>::quiet_NaN();
    BOOST_CHECK_THROW(Hedge::calculate({c}, 0, 1.0, {0.0}, {0.0}), Error);
}

BOOST_AUTO_TEST_SUITE_END()
BOOST_AUTO_TEST_SUITE_END()
