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
#include <ql/experimental/risk/bmstxohedgeratio.hpp>
#include <ql/pricingengines/blackformula.hpp>
#include <limits>

using namespace QuantLib;

BOOST_FIXTURE_TEST_SUITE(QuantLibTests, TopLevelFixture)

BOOST_AUTO_TEST_SUITE(BmsTxoHedgeRatioTests)

BOOST_AUTO_TEST_CASE(testReferencePositions) {
    BOOST_TEST_MESSAGE("Testing BMS-TXO futures hedge ratios against the Python reference...");

    // Published coefficients in gel_archives.json and gel_octobre.json.
    const BmsTxoHedgeRatio archives({{
        -0.0006205056571300297, 0.008044906149007111, -0.017533898417155983, 0.012107313821231928,
        0.048721541162073286, -0.016772764442081853, 0.004442525699304026, -0.0072352913877861405,
        0.010488543337580775, -0.01003909725096971, -0.035273471833215, 0.17996354353529295
    }}, 0.25);
    const BmsTxoHedgeRatio october({{
        -0.0010940809686883675, 0.012819513574033575, 0.003959063471654334, -0.006898722281597,
        0.06678630360118055, 0.004040263065888526, -0.001953190039675666, -0.026970032765804442,
        0.05780854649706219, -0.028551908608527903, 0.02981453327039521, -0.16614917196156098
    }}, 0.50);
    struct Example {
        Option::Type type;
        Real strike;
        Time t;
        DiscountFactor discount;
        Volatility impliedVol, flatVol;
        BmsTxoHedgeRatio::MarketState state;
        Real archiveRatio, octoberRatio;
    };
    // Black marks at the given volatilities were passed through ObservedClose and
    // predict in study/revision_142/modele_opt.py. The forward is 100 throughout.
    const Example examples[] = {
        {Option::Call, 100, 0.25, 0.990, 0.22, 0.20, {0.8, 0.14, -0.3, 0.25, -2.4},
         0.458895412671, 0.410812510731},
        {Option::Put, 103, 0.12, 0.997, 0.26, 0.19, {-1.4, 0.65, 0.75, -0.4, -3.2},
         -0.659044525611, -0.718697534554},
        {Option::Call, 99, 0.05, 1.001, 0.15, 0.24, {0.6, -0.45, 0.5, -0.2, 1.0},
         0.624779870099, 0.624779870099},
        {Option::Put, 104, 0.20, 0.992, 0.23, 0.18, {-3.0, 0.8, 1.2, 0.3, -8.0},
         -0.711718984231, -0.799218984231}
    };
    for (const auto& e : examples) {
        const auto ratio = [&](const BmsTxoHedgeRatio& model) -> Real {
            return model.hedgeRatio(e.type, e.strike, 100.0, e.t, e.discount, e.impliedVol,
                                    e.flatVol, e.state);
        };
        // The reference inverts each mark to recover volatility by finite bisection.
        QL_CHECK_SMALL(ratio(archives) - e.archiveRatio, 1e-9);
        QL_CHECK_SMALL(ratio(october) - e.octoberRatio, 1e-9);
    }
}

BOOST_AUTO_TEST_CASE(testLimitsAndPositionUnits) {
    BOOST_TEST_MESSAGE("Testing hedge weights, correction limits and futures position units...");

    const BmsTxoHedgeRatio::MarketState state{};
    BmsTxoHedgeRatio::Coefficients coefficients{};
    const DiscountFactor discount = 0.99;
    const Real delta = blackFormulaForwardDerivative(Option::Call, 100.0, 100.0, 0.10, discount);
    const auto ratio = [&](Real weight, Real scale = 1.0) -> Real {
        return BmsTxoHedgeRatio(coefficients, weight)
            .hedgeRatio(Option::Call, 100.0*scale, 100.0*scale, 0.25, discount, 0.20, 0.20, state);
    };
    coefficients[0] = -10.0;
    QL_CHECK_SMALL(ratio(0.0) - delta, 1e-13);
    QL_CHECK_SMALL(ratio(0.5) - (delta - 0.175), 1e-13);
    QL_CHECK_SMALL(ratio(1.0) - (delta - 0.30), 1e-13);
    coefficients[0] = -0.1;
    QL_CHECK_SMALL(ratio(0.5, 200.0) - ratio(0.5), 1e-13);
    coefficients[0] = 10.0;
    QL_CHECK_SMALL(ratio(1.0) - delta, 1e-13);

    const BmsTxoHedgeRatio unadjusted({}, 0.0);
    for (Option::Type type : {Option::Call, Option::Put}) {
        const Real sign = Integer(type);
        QL_CHECK_SMALL(unadjusted.hedgeRatio(type, 100, 100, 0.25, discount, 0.0, 0.2, state)
                       - sign * 0.5 * discount, 1e-13);
        const Real strike = type == Option::Call ? 50.0 : 200.0;
        QL_CHECK_SMALL(unadjusted.hedgeRatio(type, strike, 100, 0.25, 2.0, 0.0, 0.2, state)
                       - sign * 1.5, 1e-13);
    }
}

BOOST_AUTO_TEST_CASE(testInvalidInputs) {
    BOOST_TEST_MESSAGE("Testing input validation for BMS-TXO hedge ratios...");

    const Real nan = std::numeric_limits<Real>::quiet_NaN();
    BmsTxoHedgeRatio::Coefficients bad{};
    bad[11] = nan;
    BOOST_CHECK_THROW(BmsTxoHedgeRatio(bad, 0.5), Error);
    BOOST_CHECK_THROW(BmsTxoHedgeRatio({}, -0.1), Error);
    BOOST_CHECK_THROW(BmsTxoHedgeRatio({}, 1.1), Error);
    BOOST_CHECK_THROW(BmsTxoHedgeRatio({}, nan), Error);
    const BmsTxoHedgeRatio model({}, 0.5);
    BOOST_CHECK_THROW(model.hedgeRatio(Option::Call, 0, 100, 0.25, 1, 0.2, 0.2, {}), Error);
    BOOST_CHECK_THROW(model.hedgeRatio(Option::Call, 100, 0, 0.25, 1, 0.2, 0.2, {}), Error);
    BOOST_CHECK_THROW(model.hedgeRatio(Option::Call, 100, 100, 0, 1, 0.2, 0.2, {}), Error);
    BOOST_CHECK_THROW(model.hedgeRatio(Option::Call, 100, 100, 0.25, 0, 0.2, 0.2, {}), Error);
    BOOST_CHECK_THROW(model.hedgeRatio(Option::Put, 100, 100, 0.25, 1, -0.1, 0.2, {}), Error);
    BOOST_CHECK_THROW(model.hedgeRatio(Option::Put, 100, 100, 0.25, 1, 0.2, 0, {}), Error);
    BOOST_CHECK_THROW(model.hedgeRatio(Option::Put, 100, 100, 0.25, 1, 0.2, 0.2,
                                      {0.0, 0.0, nan, 0.0, 0.0}), Error);
}

BOOST_AUTO_TEST_SUITE_END()
BOOST_AUTO_TEST_SUITE_END()
