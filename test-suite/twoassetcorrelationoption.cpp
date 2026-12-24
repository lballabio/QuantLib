/* -*- mode: c++; tab-width: 4; indent-tabs-mode: nil; c-basic-offset: 4 -*- */

/*
 Copyright (C) 2014 Master IMAFA - Polytech'Nice Sophia - Université de Nice Sophia Antipolis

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
#include <ql/instruments/twoassetcorrelationoption.hpp>
#include <ql/instruments/vanillaoption.hpp>
#include <ql/pricingengines/exotic/analytictwoassetcorrelationengine.hpp>
#include <ql/pricingengines/vanilla/analyticeuropeanengine.hpp>
#include <ql/quotes/simplequote.hpp>
#include <ql/termstructures/volatility/equityfx/blackvariancesurface.hpp>
#include <ql/utilities/dataformatters.hpp>
#include <ql/time/calendars/nullcalendar.hpp>
#include <ql/time/daycounters/actual360.hpp>

using namespace QuantLib;
using namespace boost::unit_test_framework;

BOOST_FIXTURE_TEST_SUITE(QuantLibTests, TopLevelFixture)

BOOST_AUTO_TEST_SUITE(TwoAssetCorrelationOptionTests)

BOOST_AUTO_TEST_CASE(testAnalyticEngine) {
    BOOST_TEST_MESSAGE(
        "Testing analytic engine for two-asset correlation option...");

    Date today = Settings::instance().evaluationDate();
    DayCounter dc = Actual360();

    Option::Type type = Option::Call;
    Real strike1 = 50.0;
    Real strike2 = 70.0;
    Date exDate = today + 180;

    ext::shared_ptr<Exercise> exercise =
        ext::make_shared<EuropeanExercise>(exDate);

    TwoAssetCorrelationOption option(type, strike1, strike2, exercise);

    Handle<Quote> underlying1(ext::make_shared<SimpleQuote>(52.0));
    Handle<Quote> underlying2(ext::make_shared<SimpleQuote>(65.0));
    Handle<YieldTermStructure> dividendTS1(flatRate(today, 0.0, dc));
    Handle<YieldTermStructure> dividendTS2(flatRate(today, 0.0, dc));
    Handle<YieldTermStructure> riskFreeTS(flatRate(today, 0.1, dc));
    Handle<BlackVolTermStructure> blackVolTS1(flatVol(today, 0.2, dc));
    Handle<BlackVolTermStructure> blackVolTS2(flatVol(today, 0.3, dc));
    Handle<Quote> correlation(ext::make_shared<SimpleQuote>(0.75));

    auto process1 =
        ext::make_shared<BlackScholesMertonProcess>(underlying1,
                                                      dividendTS1,
                                                      riskFreeTS,
                                                      blackVolTS1);

    auto process2 =
        ext::make_shared<BlackScholesMertonProcess>(underlying2,
                                                      dividendTS2,
                                                      riskFreeTS,
                                                      blackVolTS2);

    option.setPricingEngine(
          ext::make_shared<AnalyticTwoAssetCorrelationEngine>(process1,
                                                                process2,
                                                                correlation));

    Real calculated = option.NPV();
    Real expected = 4.7073;
    Real error = std::fabs(calculated-expected);
    Real tolerance = 1e-4;
    if (error > tolerance)
        BOOST_ERROR("Failed to reproduce holder-extensible option value"
                    << "\n    expected:   " << expected
                    << "\n    calculated: " << calculated
                    << "\n    error:      " << error);
}

BOOST_AUTO_TEST_CASE(testVolatilityOfSecondAsset) {
    BOOST_TEST_MESSAGE(
        "Testing volatility of second asset for two-asset correlation option...");

    Date today = Settings::instance().evaluationDate();
    DayCounter dc = Actual360();
    Date exDate = today + 180;
    auto exercise = ext::make_shared<EuropeanExercise>(exDate);

    Handle<YieldTermStructure> dividendTS(flatRate(today, 0.01, dc));
    Handle<YieldTermStructure> riskFreeTS(flatRate(today, 0.04, dc));
    Handle<Quote> correlation(ext::make_shared<SimpleQuote>(0.5));

    auto process1 = ext::make_shared<BlackScholesMertonProcess>(
        Handle<Quote>(ext::make_shared<SimpleQuote>(100.0)), dividendTS, riskFreeTS,
        Handle<BlackVolTermStructure>(flatVol(today, 0.2, dc)));

    // the volatility of the second asset depends on the strike
    std::vector<Real> strikes = {50.0, 150.0, 200.0, 250.0};
    Matrix vols(4, 1);
    vols[0][0] = 0.45;
    vols[1][0] = 0.30;
    vols[2][0] = 0.25;
    vols[3][0] = 0.22;
    auto process2 = ext::make_shared<BlackScholesMertonProcess>(
        Handle<Quote>(ext::make_shared<SimpleQuote>(200.0)), dividendTS, riskFreeTS,
        Handle<BlackVolTermStructure>(ext::make_shared<BlackVarianceSurface>(
            today, NullCalendar(), std::vector<Date>{exDate}, strikes, vols, dc)));

    // The first asset is practically certain to end in the money, so the
    // option is worth as much as a European option on the second.
    Real strike1 = 50.0;
    auto engine =
        ext::make_shared<AnalyticTwoAssetCorrelationEngine>(process1, process2, correlation);
    auto europeanEngine = ext::make_shared<AnalyticEuropeanEngine>(process2);

    for (Real strike2 : {180.0, 200.0, 220.0}) {
        TwoAssetCorrelationOption option(Option::Call, strike1, strike2, exercise);
        option.setPricingEngine(engine);

        VanillaOption european(ext::make_shared<PlainVanillaPayoff>(Option::Call, strike2),
                               exercise);
        european.setPricingEngine(europeanEngine);

        QL_CHECK_CLOSE(option.NPV(), european.NPV(), 1e-3);
    }
}

BOOST_AUTO_TEST_SUITE_END()

BOOST_AUTO_TEST_SUITE_END()
