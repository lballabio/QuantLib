/* -*- mode: c++; tab-width: 4; indent-tabs-mode: nil; c-basic-offset: 4 -*- */

/*
 Copyright (C) 2007 Marco Bianchetti
 Copyright (C) 2007 Giorgio Facchinetti
 Copyright (C) 2006 Chiara Fornarola
 Copyright (C) 2005 StatPro Italia srl
 Copyright (C) 2013 Peter Caspers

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
#include <ql/cashflows/iborcoupon.hpp>
#include <ql/models/shortrate/onefactormodels/hullwhite.hpp>
#include <ql/models/shortrate/onefactormodels/vasicek.hpp>
#include <ql/models/shortrate/onefactormodels/coxingersollross.hpp>
#include <ql/models/shortrate/onefactormodels/extendedcoxingersollross.hpp>
#include <ql/models/shortrate/twofactormodels/g2.hpp>
#include <ql/models/shortrate/calibrationhelpers/swaptionhelper.hpp>
#include <ql/pricingengines/swaption/jamshidianswaptionengine.hpp>
#include <ql/pricingengines/swaption/fdg2swaptionengine.hpp>
#include <ql/pricingengines/swaption/fdhullwhiteswaptionengine.hpp>
#include <ql/pricingengines/swaption/g2swaptionengine.hpp>
#include <ql/pricingengines/swaption/treeswaptionengine.hpp>
#include <ql/pricingengines/swap/treeswapengine.hpp>
#include <ql/pricingengines/swap/discountingswapengine.hpp>
#include <ql/indexes/ibor/euribor.hpp>
#include <ql/indexes/ibor/estr.hpp>
#include <ql/instruments/overnightindexedswap.hpp>
#include <ql/indexes/indexmanager.hpp>
#include <ql/math/optimization/simplex.hpp>
#include <ql/math/optimization/levenbergmarquardt.hpp>
#include <ql/shared_ptr.hpp>
#include <ql/termstructures/yield/discountcurve.hpp>
#include <ql/termstructures/yield/flatforward.hpp>
#include <ql/termstructures/yield/zerocurve.hpp>
#include <ql/time/calendars/target.hpp>
#include <ql/time/daycounters/thirty360.hpp>
#include <ql/time/daycounters/actual360.hpp>
#include <ql/time/daycounters/actual365fixed.hpp>
#include <ql/time/schedule.hpp>
#include <ql/quotes/simplequote.hpp>

using namespace QuantLib;
using namespace boost::unit_test_framework;

BOOST_FIXTURE_TEST_SUITE(QuantLibTests, TopLevelFixture)

BOOST_AUTO_TEST_SUITE(ShortRateModelTests)

struct CalibrationData {
    Integer start;
    Integer length;
    Volatility volatility;
};

BOOST_AUTO_TEST_CASE(testHullWhiteUpdatesR0WhenTermStructureRelinks) {
    BOOST_TEST_MESSAGE("Testing Hull-White r0 update when the term structure is relinked...");

    Date today(19, May, 2026);
    Settings::instance().evaluationDate() = today;

    RelinkableHandle<YieldTermStructure> termStructure;
    termStructure.linkTo(flatRate(today, 0.02, Actual365Fixed()));

    HullWhite model(termStructure);

    termStructure.linkTo(flatRate(today, 0.05, Actual365Fixed()));

    const Rate expected =
        termStructure->forwardRate(0.0, 0.0, Continuous, NoFrequency);
    const Real tolerance = 1.0e-12;

    if (std::fabs(model.r0() - expected) > tolerance) {
        BOOST_ERROR("failed to update r0 after relinking the term structure:\n"
                    << "expected:   " << expected << "\n"
                    << "calculated: " << model.r0());
    }
}

BOOST_AUTO_TEST_CASE(testExtendedCoxIngersollRossUpdatesWhenTermStructureRelinks) {
    BOOST_TEST_MESSAGE(
        "Testing extended CIR updates when the term structure is relinked...");

    Date today(19, May, 2026);
    Settings::instance().evaluationDate() = today;

    RelinkableHandle<YieldTermStructure> termStructure;
    termStructure.linkTo(flatRate(today, 0.02, Actual365Fixed()));

    auto model = ext::make_shared<ExtendedCoxIngersollRoss>(
        termStructure, 0.02, 1.0, 1e-4, 0.02);

    Flag flag;
    flag.registerWith(model);

    termStructure.linkTo(flatRate(today, 0.05, Actual365Fixed()));

    if (!flag.isUp())
        BOOST_FAIL("extended CIR model was not notified of the curve relink");
}


BOOST_AUTO_TEST_CASE(testCachedHullWhite) {
    BOOST_TEST_MESSAGE("Testing Hull-White calibration against cached values using swaptions with start delay...");

    bool usingAtParCoupons  = IborCoupon::Settings::instance().usingAtParCoupons();

    Date today(15, February, 2002);
    Date settlement(19, February, 2002);
    Settings::instance().evaluationDate() = today;
    Handle<YieldTermStructure> termStructure(flatRate(settlement,0.04875825,
                                                      Actual365Fixed()));
    auto model = ext::make_shared<HullWhite>(termStructure);
    CalibrationData data[] = {{ 1, 5, 0.1148 },
                              { 2, 4, 0.1108 },
                              { 3, 3, 0.1070 },
                              { 4, 2, 0.1021 },
                              { 5, 1, 0.1000 }};
    ext::shared_ptr<IborIndex> index(new Euribor6M(termStructure));

    ext::shared_ptr<PricingEngine> engine(
                                     new JamshidianSwaptionEngine(model));

    std::vector<ext::shared_ptr<CalibrationHelper> > swaptions;
    for (auto& i : data) {
        ext::shared_ptr<Quote> vol(new SimpleQuote(i.volatility));
        ext::shared_ptr<BlackCalibrationHelper> helper(
            new SwaptionHelper(Period(i.start, Years), Period(i.length, Years), Handle<Quote>(vol),
                               index, Period(1, Years), Thirty360(Thirty360::BondBasis), Actual360(), termStructure));
        helper->setPricingEngine(engine);
        swaptions.push_back(helper);
    }

    // Set up the optimization problem
    // Real simplexLambda = 0.1;
    // Simplex optimizationMethod(simplexLambda);
    LevenbergMarquardt optimizationMethod(1.0e-8,1.0e-8,1.0e-8);
    EndCriteria endCriteria(10000, 100, 1e-6, 1e-8, 1e-8);

    //Optimize
    model->calibrate(swaptions, optimizationMethod, endCriteria);
    EndCriteria::Type ecType = model->endCriteria();

    // Check and print out results
    Real cachedA, cachedSigma;
    if (!usingAtParCoupons) {
        cachedA = 0.0464158, cachedSigma = 0.00579933;
    } else {
        cachedA = 0.0464041, cachedSigma = 0.00579912;
    }

    Real tolerance = 1.3e-5;
    Array xMinCalculated = model->params();
    Real yMinCalculated = model->value(xMinCalculated, swaptions);
    Array xMinExpected(2);
    xMinExpected[0]= cachedA;
    xMinExpected[1]= cachedSigma;
    Real yMinExpected = model->value(xMinExpected, swaptions);
    if (std::fabs(xMinCalculated[0]-cachedA) > tolerance
        || std::fabs(xMinCalculated[1]-cachedSigma) > tolerance) {
        BOOST_ERROR("Failed to reproduce cached calibration results:\n"
                    << "calculated: a = " << xMinCalculated[0] << ", "
                    << "sigma = " << xMinCalculated[1] << ", "
                    << "f(a) = " << yMinCalculated << ",\n"
                    << "expected:   a = " << xMinExpected[0] << ", "
                    << "sigma = " << xMinExpected[1] << ", "
                    << "f(a) = " << yMinExpected << ",\n"
                    << "difference: a = " << xMinCalculated[0]-xMinExpected[0] << ", "
                    << "sigma = " << xMinCalculated[1]-xMinExpected[1] << ", "
                    << "f(a) = " << yMinCalculated - yMinExpected << ",\n"
                    << "end criteria = " << ecType );
    }
}

BOOST_AUTO_TEST_CASE(testCachedHullWhiteFixedReversion) {
    BOOST_TEST_MESSAGE("Testing Hull-White calibration with fixed reversion against cached values...");

    bool usingAtParCoupons = IborCoupon::Settings::instance().usingAtParCoupons();

    Date today(15, February, 2002);
    Date settlement(19, February, 2002);
    Settings::instance().evaluationDate() = today;
    Handle<YieldTermStructure> termStructure(flatRate(settlement,0.04875825,
                                                      Actual365Fixed()));
    auto model = ext::make_shared<HullWhite>(termStructure,0.05,0.01);
    CalibrationData data[] = {{ 1, 5, 0.1148 },
                              { 2, 4, 0.1108 },
                              { 3, 3, 0.1070 },
                              { 4, 2, 0.1021 },
                              { 5, 1, 0.1000 }};
    ext::shared_ptr<IborIndex> index(new Euribor6M(termStructure));

    ext::shared_ptr<PricingEngine> engine(
                                     new JamshidianSwaptionEngine(model));

    std::vector<ext::shared_ptr<CalibrationHelper> > swaptions;
    for (auto& i : data) {
        ext::shared_ptr<Quote> vol(new SimpleQuote(i.volatility));
        ext::shared_ptr<BlackCalibrationHelper> helper(
            new SwaptionHelper(Period(i.start, Years), Period(i.length, Years), Handle<Quote>(vol),
                               index, Period(1, Years), Thirty360(Thirty360::BondBasis),
                               Actual360(), termStructure));
        helper->setPricingEngine(engine);
        swaptions.push_back(helper);
    }

    // Set up the optimization problem
    //Real simplexLambda = 0.1;
    //Simplex optimizationMethod(simplexLambda);
    LevenbergMarquardt optimizationMethod;//(1.0e-18,1.0e-18,1.0e-18);
    EndCriteria endCriteria(1000,500,1E-8,1E-8,1E-8);

    //Optimize
    model->calibrate(swaptions, optimizationMethod, endCriteria, Constraint(), std::vector<Real>(),
        HullWhite::FixedReversion());
    EndCriteria::Type ecType = model->endCriteria();

    // Check and print out results
    Real cachedA, cachedSigma;
    if (!usingAtParCoupons) {
        cachedA = 0.05, cachedSigma = 0.00585859;
    } else {
        cachedA = 0.05, cachedSigma = 0.00585858;
    }

    Real tolerance = 1.0e-5;
    Array xMinCalculated = model->params();
    Real yMinCalculated = model->value(xMinCalculated, swaptions);
    Array xMinExpected(2);
    xMinExpected[0]= cachedA;
    xMinExpected[1]= cachedSigma;
    Real yMinExpected = model->value(xMinExpected, swaptions);
    if (std::fabs(xMinCalculated[0]-cachedA) > tolerance
        || std::fabs(xMinCalculated[1]-cachedSigma) > tolerance) {
        BOOST_ERROR("Failed to reproduce cached calibration results:\n"
                    << "calculated: a = " << xMinCalculated[0] << ", "
                    << "sigma = " << xMinCalculated[1] << ", "
                    << "f(a) = " << yMinCalculated << ",\n"
                    << "expected:   a = " << xMinExpected[0] << ", "
                    << "sigma = " << xMinExpected[1] << ", "
                    << "f(a) = " << yMinExpected << ",\n"
                    << "difference: a = " << xMinCalculated[0]-xMinExpected[0] << ", "
                    << "sigma = " << xMinCalculated[1]-xMinExpected[1] << ", "
                    << "f(a) = " << yMinCalculated - yMinExpected << ",\n"
                    << "end criteria = " << ecType );
    }
}

BOOST_AUTO_TEST_CASE(testCachedHullWhite2) {
    BOOST_TEST_MESSAGE("Testing Hull-White calibration against cached "
                        "values using swaptions without start delay...");

    bool usingAtParCoupons = IborCoupon::Settings::instance().usingAtParCoupons();

    Date today(15, February, 2002);
    Date settlement(19, February, 2002);
    Settings::instance().evaluationDate() = today;
    Handle<YieldTermStructure> termStructure(flatRate(settlement,0.04875825,
                                                      Actual365Fixed()));
    auto model = ext::make_shared<HullWhite>(termStructure);
    CalibrationData data[] = {{ 1, 5, 0.1148 },
                              { 2, 4, 0.1108 },
                              { 3, 3, 0.1070 },
                              { 4, 2, 0.1021 },
                              { 5, 1, 0.1000 }};
    ext::shared_ptr<IborIndex> index(new Euribor6M(termStructure));
    ext::shared_ptr<IborIndex> index0(new IborIndex(
        index->familyName(),index->tenor(),0,index->currency(),index->fixingCalendar(),
        index->businessDayConvention(),index->endOfMonth(),index->dayCounter(),termStructure)); // Euribor 6m with zero fixing days

    ext::shared_ptr<PricingEngine> engine(
                                     new JamshidianSwaptionEngine(model));

    std::vector<ext::shared_ptr<CalibrationHelper> > swaptions;
    for (auto& i : data) {
        ext::shared_ptr<Quote> vol(new SimpleQuote(i.volatility));
        ext::shared_ptr<BlackCalibrationHelper> helper(
            new SwaptionHelper(Period(i.start, Years), Period(i.length, Years), Handle<Quote>(vol),
                               index0, Period(1, Years), Thirty360(Thirty360::BondBasis),
                               Actual360(), termStructure));
        helper->setPricingEngine(engine);
        swaptions.push_back(helper);
    }

    // Set up the optimization problem
    // Real simplexLambda = 0.1;
    // Simplex optimizationMethod(simplexLambda);
    LevenbergMarquardt optimizationMethod(1.0e-8,1.0e-8,1.0e-8);
    EndCriteria endCriteria(10000, 100, 1e-6, 1e-8, 1e-8);

    //Optimize
    model->calibrate(swaptions, optimizationMethod, endCriteria);
    EndCriteria::Type ecType = model->endCriteria();

    // Check and print out results
    // The cached values were produced with an older version of the
    // JamshidianEngine not accounting for the delay between option
    // expiry and underlying start
    Real cachedA, cachedSigma;
    if (!usingAtParCoupons)
        cachedA = 0.0482041, cachedSigma = 0.00582699;
    else
        cachedA = 0.0482063, cachedSigma = 0.00582687;

    Real tolerance = 1.0e-5;
    Array xMinCalculated = model->params();
    Real yMinCalculated = model->value(xMinCalculated, swaptions);
    Array xMinExpected(2);
    xMinExpected[0]= cachedA;
    xMinExpected[1]= cachedSigma;
    Real yMinExpected = model->value(xMinExpected, swaptions);
    if (std::fabs(xMinCalculated[0]-cachedA) > tolerance
        || std::fabs(xMinCalculated[1]-cachedSigma) > tolerance) {
        BOOST_ERROR("Failed to reproduce cached calibration results:\n"
                    << "calculated: a = " << xMinCalculated[0] << ", "
                    << "sigma = " << xMinCalculated[1] << ", "
                    << "f(a) = " << yMinCalculated << ",\n"
                    << "expected:   a = " << xMinExpected[0] << ", "
                    << "sigma = " << xMinExpected[1] << ", "
                    << "f(a) = " << yMinExpected << ",\n"
                    << "difference: a = " << xMinCalculated[0]-xMinExpected[0] << ", "
                    << "sigma = " << xMinCalculated[1]-xMinExpected[1] << ", "
                    << "f(a) = " << yMinCalculated - yMinExpected << ",\n"
                    << "end criteria = " << ecType );
    }
}

BOOST_AUTO_TEST_CASE(testSwaps) {
    BOOST_TEST_MESSAGE("Testing Hull-White swap pricing against known values...");

    Date today = Settings::instance().evaluationDate();
    Calendar calendar = TARGET();
    today = calendar.adjust(today);
    Settings::instance().evaluationDate() = today;

    Date settlement = calendar.advance(today,2,Days);

    std::vector<Date> dates = {
        settlement,
        calendar.advance(settlement,1,Weeks),
        calendar.advance(settlement,1,Months),
        calendar.advance(settlement,3,Months),
        calendar.advance(settlement,6,Months),
        calendar.advance(settlement,9,Months),
        calendar.advance(settlement,1,Years),
        calendar.advance(settlement,2,Years),
        calendar.advance(settlement,3,Years),
        calendar.advance(settlement,5,Years),
        calendar.advance(settlement,10,Years),
        calendar.advance(settlement,15,Years)
    };
    std::vector<DiscountFactor> discounts = {
        1.0,
        0.999258,
        0.996704,
        0.990809,
        0.981798,
        0.972570,
        0.963430,
        0.929532,
        0.889267,
        0.803693,
        0.596903,
        0.433022
    };

    Handle<YieldTermStructure> termStructure(
       ext::shared_ptr<YieldTermStructure>(
           new DiscountCurve(dates, discounts, Actual365Fixed())));

    auto model = ext::make_shared<HullWhite>(termStructure);

    Integer start[] = { -3, 0, 3 };
    Integer length[] = { 2, 5, 10 };
    Rate rates[] = { 0.02, 0.04, 0.06 };
    ext::shared_ptr<IborIndex> euribor(new Euribor6M(termStructure));

    ext::shared_ptr<PricingEngine> engine(
                                     new TreeVanillaSwapEngine(model,120));

    Real tolerance = 1.0e-8;

    for (Size i=0; i<std::size(start); i++) {

        Date startDate = calendar.advance(settlement,start[i],Months);
        if (startDate < today) {
            Date fixingDate = calendar.advance(startDate,-2,Days);
            euribor->addFixing(fixingDate, 0.03);
        }

        for (Size j=0; j<std::size(length); j++) {

            Date maturity = calendar.advance(startDate,length[i],Years);
            Schedule fixedSchedule(startDate, maturity, Period(Annual),
                                   calendar, Unadjusted, Unadjusted,
                                   DateGeneration::Forward, false);
            Schedule floatSchedule(startDate, maturity, Period(Semiannual),
                                   calendar, Following, Following,
                                   DateGeneration::Forward, false);
            for (Real rate : rates) {

                VanillaSwap swap(Swap::Payer, 1000000.0, fixedSchedule, rate,
                                 Thirty360(Thirty360::BondBasis),
                                 floatSchedule, euribor, 0.0, Actual360());
                swap.setPricingEngine(ext::shared_ptr<PricingEngine>(
                                     new DiscountingSwapEngine(termStructure)));
                Real expected = swap.NPV();
                swap.setPricingEngine(engine);
                Real calculated = swap.NPV();

                Real error = std::fabs((expected-calculated)/expected);
                if (error > tolerance) {
                    BOOST_ERROR("Failed to reproduce swap NPV:"
                                << std::fixed << std::setprecision(9)
                                << "\n    calculated: " << calculated
                                << "\n    expected:   " << expected
                                << std::scientific
                                << "\n    rel. error: " << error);
                }
            }
        }
    }
}

BOOST_AUTO_TEST_CASE(testFuturesConvexityBias) {
    BOOST_TEST_MESSAGE("Testing Hull-White futures convexity bias...");

    // G. Kirikos, D. Novak, "Convexity Conundrums", Risk Magazine, March 1997
    Real futureQuote = 94.0;
    Real sigma = 0.015;
    Time t = 5.0;
    Real tolerance = 0.0000001;

    for (auto [T, a, expectedForward] : {
        std::tuple{5.25,  0.03, 0.0573037},
        std::tuple{5.25,  1e-4, 0.0568627},
        std::tuple{5.25,  0.0,  0.0568611},
        std::tuple{5.001, 0.03, 0.0575736},
        std::tuple{5.0,   0.03, 0.0575747},
    }) {
        Rate futureImpliedRate = (100.0-futureQuote)/100.0;
        Rate calculatedForward =
            futureImpliedRate - HullWhite::convexityBias(futureQuote,t,T,sigma,a);

        Real error = std::fabs(calculatedForward-expectedForward);
        if (!(error < tolerance)) {
            BOOST_ERROR("Failed to reproduce convexity bias:"
                        << "\ncalculated: " << calculatedForward
                        << "\n  expected: " << expectedForward
                        << std::scientific
                        << "\n     error: " << error
                        << "\n tolerance: " << tolerance);
        }
    }
}

BOOST_AUTO_TEST_CASE(testG2DiscountBondForSmallMeanReversion) {
    BOOST_TEST_MESSAGE("Testing zero-bond pricing for G2 model with "
                       "mean reversion close to zero...");

    struct Case {
        Rate r;
        Real a;
        Volatility sigma;
        Real b;
        Volatility eta;
        Real rho;
        Time t, T;
        Real x, y;
        Real expected;
    };

    // reference values computed with 60-digit arithmetic
    const Case cases[] = {
        { 0.03, 1e-9, 0.01, 0.1, 0.005, -0.5, 1.0, 5.0, 0.01, -0.01, 0.88003659072582035 },
        { 0.03, 1e-8, 0.01, 0.1, 0.005, -0.5, 1.0, 5.0, 0.01, -0.01, 0.88003659138856715 },
        { 0.03, 1e-7, 0.01, 0.1, 0.005, -0.5, 1.0, 5.0, 0.01, -0.01, 0.88003659801603423 },
        { 0.03, 1e-6, 0.01, 0.1, 0.005, -0.5, 1.0, 5.0, 0.01, -0.01, 0.88003666429061573 },
        { 0.03, 1e-5, 0.01, 0.1, 0.005, -0.5, 1.0, 5.0, 0.01, -0.01, 0.88003732702749102 },
        { 0.03, 0.0001, 0.01, 0.1, 0.005, -0.5, 1.0, 5.0, 0.01, -0.01, 0.88004395350237115 },
        { 0.03, 0.001, 0.01, 0.1, 0.005, -0.5, 1.0, 5.0, 0.01, -0.01, 0.88011012895729353 },
        { 0.03, 0.1, 0.01, 1e-9, 0.005, -0.5, 1.0, 5.0, 0.01, -0.01, 0.89274066161481982 },
        { 0.03, 0.1, 0.01, 1e-7, 0.005, -0.5, 1.0, 5.0, 0.01, -0.01, 0.89274065456434843 },
        { 0.03, 0.1, 0.01, 1e-5, 0.005, -0.5, 1.0, 5.0, 0.01, -0.01, 0.89273994952677022 },
        { 0.03, 0.1, 0.01, 0.001, 0.005, -0.5, 1.0, 5.0, 0.01, -0.01, 0.89266954128089552 },
        { 0.03, 1e-7, 0.01, 2e-7, 0.005, -0.5, 1.0, 5.0, 0.01, -0.01, 0.88625548898935952 },
        { 0.03, 1e-6, 0.01, 1e-6, 0.005, -0.5, 1.0, 5.0, 0.01, -0.01, 0.8862554988312159 },
        { 0.03, 1e-5, 0.01, 0.001, 0.005, -0.5, 1.0, 5.0, 0.01, -0.01, 0.88618543097653418 },
        { 0.03, 0.2, 0.01, 0.3, 0.005, -0.5, 1.0, 5.0, 0.01, -0.01, 0.88288328570041449 },
        { 0.03, 0.4, 0.01, 0.1, 0.005, -0.5, 1.0, 5.0, 0.01, -0.01, 0.89837482145762172 },
        { 0.03, 0.5, 0.01, 0.125, 0.005, -0.5, 1.0, 5.0, 0.01, -0.01, 0.899459669703478 },
        { 0.03, 0.45, 0.01, 0.04, 0.005, -0.5, 1.0, 5.0, 0.01, -0.01, 0.90323235067173138 },
        { 0.03, 1.0, 0.01, 0.03, 0.005, -0.5, 1.0, 5.0, 0.01, -0.01, 0.91184613030830664 },
        { 0.03, 3.0, 0.01, 5.0, 0.005, -0.5, 1.0, 5.0, 0.01, -0.01, 0.88573682792113109 },
        { 0.05, 1e-6, 0.02, 0.05, 0.01, 0.8, 0.5, 10.0, -0.02, 0.015, 0.6600529015892483 },
        { 0.05, 0.03, 0.02, 1e-7, 0.01, -0.9, 2.0, 30.0, 0.0, 0.0, 0.23888590049897576 },
    };

    const Date today = Settings::instance().evaluationDate();
    const Real tolerance = 1e-14;
    for (const auto& c : cases) {
        const Handle<YieldTermStructure> termStructure(flatRate(today, c.r, Actual365Fixed()));
        const G2 model(termStructure, c.a, c.sigma, c.b, c.eta, c.rho);
        const Real calculated = model.discountBond(c.t, c.T, c.x, c.y);
        const Real error = std::fabs(calculated/c.expected - 1.0);
        if (error > tolerance) {
            BOOST_ERROR("Failed to reproduce zero-bond price:"
                        << "\n  a, b          : " << c.a << ", " << c.b
                        << "\n  t, T          : " << c.t << ", " << c.T
                        << std::setprecision(17)
                        << "\n  calculated    : " << calculated
                        << "\n  expected      : " << c.expected
                        << std::scientific
                        << "\n  rel. error    : " << error
                        << "\n  tolerance     : " << tolerance);
        }
    }
}

BOOST_AUTO_TEST_CASE(testExtendedCoxIngersollRossDiscountFactor) {
    BOOST_TEST_MESSAGE("Testing zero-bond pricing for extended CIR model...");

    const Date today = Settings::instance().evaluationDate();

    const Rate rate = 0.1;
    const Handle<YieldTermStructure> rTS(
        flatRate(today, rate, Actual365Fixed()));

    const Time now = 1.5;
    const Time maturity = 2.5;

    const ExtendedCoxIngersollRoss cirModel(rTS, rate, 1.0, 1e-4, rate);

    const Real expected = rTS->discount(maturity)/rTS->discount(now);
    const Real calculated = cirModel.discountBond(now, maturity, rate);

    const Real tol = 1e-6;
    const Real diff = std::fabs(expected-calculated);

    if (diff > tol) {
        BOOST_ERROR("Failed to reproduce zero bound price:"
                    << "\n  calculated: " << calculated
                    << "\n  expected  : " << expected
                    << std::scientific
                    << "\n  difference: " << diff
                    << "\n  tolerance : " << tol);
    }
}

BOOST_AUTO_TEST_CASE(testCoxIngersollRossShortExpiryBondOptions) {
    BOOST_TEST_MESSAGE("Testing short-expiry bond options for CIR model...");

    // For short option expiries, the arguments of the non-central
    // chi-square distribution in the closed formula become very
    // large; it used to return 0, so that in-the-money calls were
    // priced at 0 and puts at minus their intrinsic value.
    const CoxIngersollRoss model(0.03, 0.04, 0.3, 0.1);
    const Time bondMaturity = 1.0;

    // reference values computed with the closed formula and a
    // 40-digit evaluation of the non-central chi-square distribution
    struct Case {
        Time expiry;
        Real strike;
        Real call, put;
    };
    const Case cases[] = {
        {1.0/52, 0.90, 0.0696854342991965, 0.0},
        {1.0/365, 0.97, 6.19091004229057e-5, 8.16319849046085e-4}
    };

    const Real tolerance = 1e-12;
    for (const auto& c : cases) {
        const Real call = model.discountBondOption(Option::Call, c.strike,
                                                   c.expiry, bondMaturity);
        const Real put = model.discountBondOption(Option::Put, c.strike,
                                                  c.expiry, bondMaturity);

        if (std::fabs(call - c.call) > tolerance
            || std::fabs(put - c.put) > tolerance) {
            BOOST_ERROR("Failed to reproduce CIR bond option prices:"
                        << "\n  expiry    : " << c.expiry
                        << "\n  strike    : " << c.strike
                        << std::scientific
                        << "\n  call      : " << call
                        << "\n  expected  : " << c.call
                        << "\n  put       : " << put
                        << "\n  expected  : " << c.put
                        << "\n  tolerance : " << tolerance);
        }
    }
}

BOOST_AUTO_TEST_CASE(testVasicekDiscountFactorForSmallMeanReversion) {
    BOOST_TEST_MESSAGE("Testing zero-bond pricing for Vasicek model with small mean reversion...");

    const Rate r0 = 0.05;
    const Real a = 1e-12;
    const Real b = 0.05;
    const Volatility sigma = 0.01;
    const Real lambda = 0.0;
    const Time now = 0.0;
    const Time maturity = 1.0;

    const Vasicek model(r0, a, b, sigma, lambda);

    const Real expected = std::exp(-r0*maturity + sigma*sigma*maturity*maturity*maturity/6.0);
    const Real calculated = model.discountBond(now, maturity, r0);

    const Real tolerance = 1e-12;
    const Real error = std::fabs(expected-calculated);
    if (error > tolerance) {
        BOOST_ERROR("Failed to reproduce small-mean-reversion zero-bond price:"
                    << "\n  calculated: " << calculated
                    << "\n  expected  : " << expected
                    << std::scientific
                    << "\n  error     : " << error
                    << "\n  tolerance : " << tolerance);
    }
}

BOOST_AUTO_TEST_CASE(testHullWhiteForwardStartBondOptionForSmallMeanReversion) {
    BOOST_TEST_MESSAGE("Testing Hull-White forward-start bond option across small mean-reversion speeds...");

    // Reference values: the model's own closed form for the forward-start
    // option variance, evaluated in 60-digit arithmetic so that the
    // cancellation between its exponential terms does not occur.
    // Flat 3% curve, sigma = 1%, call struck at 0.9 with a 5-year maturity
    // on a zero-coupon bond running from 7 to 10 years.
    const Date today(6, October, 2026);
    const Handle<YieldTermStructure> curve(
        ext::make_shared<FlatForward>(today, 0.03, Actual365Fixed()));
    const Volatility sigma = 0.01;

    struct Datum {
        Real a;
        Real expected;
    };
    const Datum data[] = {
        {  1e-10, 0.02583033167966132 },
        {  1e-08, 0.025830330541905436 },
        {  1e-07, 0.025830320198673824 },
        {  1e-06, 0.02583021676672261 },
        {  1e-05, 0.025829182483700523 },
        { 0.0001, 0.025818843301606956 },
        {  0.001, 0.025715815418306653 },
        {   0.01, 0.024721072199122764 },
        {    0.1, 0.017614510032769554 }
    };

    const Real tolerance = 1e-13;
    for (const auto& d : data) {
        const HullWhite model(curve, d.a, sigma);
        const Real calculated =
            model.discountBondOption(Option::Call, 0.9, 5.0, 7.0, 10.0);
        const Real error = std::fabs(calculated - d.expected);
        if (error > tolerance) {
            BOOST_ERROR("Failed to reproduce forward-start bond option price for small mean reversion:"
                        << "\n  a         : " << d.a
                        << std::setprecision(16)
                        << "\n  calculated: " << calculated
                        << "\n  expected  : " << d.expected
                        << std::scientific
                        << "\n  error     : " << error
                        << "\n  tolerance : " << tolerance);
        }
    }
}

BOOST_AUTO_TEST_CASE(testVasicekDiscountFactorJustAboveSmallMeanReversionCutoff) {
    BOOST_TEST_MESSAGE("Testing zero-bond pricing for Vasicek model with "
                       "mean reversion close to zero...");

    struct Case {
        Rate r0;
        Real a, b;
        Volatility sigma;
        Real lambda;
        Time maturity;
        Real expected;
    };

    // reference values computed with 60-digit arithmetic
    const Case cases[] = {
        { 0.03, 1.5e-8, 0.03, 0.01, 0.0,  5.0, 0.86250298709518503 },
        { 0.03, 2.0e-8, 0.03, 0.01, 0.0,  5.0, 0.86250298706149353 },
        { 0.03, 5.0e-8, 0.03, 0.01, 0.0,  5.0, 0.86250298685934446 },
        { 0.03, 1.0e-7, 0.03, 0.01, 0.0,  5.0, 0.86250298652242929 },
        { 0.03, 1.0e-6, 0.03, 0.01, 0.0,  5.0, 0.8625029804579708  },
        { 0.03, 1.0e-5, 0.03, 0.01, 0.0,  5.0, 0.86250291981478866 },
        { 0.03, 1.0e-4, 0.03, 0.01, 0.0,  5.0, 0.86250231352326301 },
        { 0.05, 1.0e-9, 0.04, 0.02, -0.3, 10.0, 0.87517331816777411 },
        { 0.05, 1.5e-8, 0.04, 0.02, -0.3, 10.0, 0.87517330591534837 },
        { 0.05, 1.0e-7, 0.04, 0.02, -0.3, 10.0, 0.87517323152564763 },
        { 0.05, 1.0e-5, 0.04, 0.02, -0.3, 10.0, 0.87516456763064299 },
        { 0.05, 1.0e-3, 0.04, 0.02, -0.3, 10.0, 0.87430134378833069 },
        { 0.05, 0.05,   0.04, 0.02, -0.3, 10.0, 0.8382610373371705  },
        { 0.05, 0.4,    0.04, 0.02, -0.3, 10.0, 0.73828243526215487 },
        { 0.05, 2.0,    0.04, 0.02, -0.3, 10.0, 0.68657658594684234 }
    };

    const Real tolerance = 1e-14;
    for (const auto& c : cases) {
        const Vasicek model(c.r0, c.a, c.b, c.sigma, c.lambda);
        const Real calculated = model.discountBond(0.0, c.maturity, c.r0);
        const Real error = std::fabs(calculated/c.expected - 1.0);
        if (error > tolerance) {
            BOOST_ERROR("Failed to reproduce zero-bond price:"
                        << "\n  mean reversion: " << c.a
                        << "\n  maturity      : " << c.maturity
                        << std::setprecision(17)
                        << "\n  calculated    : " << calculated
                        << "\n  expected      : " << c.expected
                        << std::scientific
                        << "\n  rel. error    : " << error
                        << "\n  tolerance     : " << tolerance);
        }
    }
}

BOOST_AUTO_TEST_CASE(testVasicekDiscountBondOptionForSmallMeanReversion) {
    BOOST_TEST_MESSAGE("Testing bond option pricing for Vasicek model with "
                       "mean reversion close to zero...");

    const Rate r0 = 0.05;
    const Real b = 0.05;
    const Volatility sigma = 0.02;
    const Real lambda = 0.1;
    const Time maturity = 2.0;
    const Time bondMaturity = 7.0;
    const Real strike = 0.9;

    struct Case {
        Real a;
        Real call, put;
    };

    // reference values computed with 60-digit arithmetic
    const Case cases[] = {
        { 1.0e-7, 0.0061208618684224086, 0.13114554144413559 },
        { 1.0e-5, 0.006120132213223925,  0.13114486562595751 },
        { 0.1,    0.0015560169600970369, 0.12618440799746233 }
    };

    const Real tolerance = 1e-13;
    for (const auto& c : cases) {
        const Vasicek model(r0, c.a, b, sigma, lambda);
        for (Option::Type type : {Option::Call, Option::Put}) {
            const Real calculated =
                model.discountBondOption(type, strike, maturity, bondMaturity);
            const Real expected = (type == Option::Call ? c.call : c.put);
            const Real error = std::fabs(calculated - expected);
            if (error > tolerance) {
                BOOST_ERROR("Failed to reproduce bond option price:"
                            << "\n  mean reversion: " << c.a
                            << "\n  option type   : " << type
                            << std::setprecision(17)
                            << "\n  calculated    : " << calculated
                            << "\n  expected      : " << expected
                            << std::scientific
                            << "\n  error         : " << error
                            << "\n  tolerance     : " << tolerance);
            }
        }
    }
}

// Curves and swaps for the tests in which the index is not forecast on
// the curve fitted by the model.
struct ForwardingCurveVars {
    Date today = Settings::instance().evaluationDate();
    Calendar calendar = TARGET();
    DayCounter dayCounter = Actual365Fixed();
    Real nominal = 10000.0;

    Handle<YieldTermStructure> discountCurve;
    RelinkableHandle<YieldTermStructure> forwardingCurve;
    ext::shared_ptr<IborIndex> index = ext::make_shared<Euribor6M>(forwardingCurve);
    // discounting curve plus 0, -20, +20 and 10 to 50 basis points
    std::vector<ext::shared_ptr<YieldTermStructure>> forwardingCurves;

    ForwardingCurveVars() {
        std::vector<Date> dates;
        for (Integer i : {0, 2, 5, 10, 30})
            dates.push_back(today + i*Years);
        auto makeCurve = [&](Spread atStart, Spread atEnd) {
            std::vector<Rate> zeros = {0.020, 0.022, 0.026, 0.030, 0.032};
            for (Size i = 0; i < zeros.size(); ++i)
                zeros[i] += atStart + (atEnd - atStart)*i/(zeros.size() - 1);
            return ext::make_shared<ZeroCurve>(dates, zeros, dayCounter);
        };
        discountCurve = Handle<YieldTermStructure>(makeCurve(0.0, 0.0));
        forwardingCurves = {makeCurve(0.0, 0.0), makeCurve(-0.0020, -0.0020),
                            makeCurve(0.0020, 0.0020), makeCurve(0.0010, 0.0050)};
    }

    ext::shared_ptr<VanillaSwap> makeSwap(Swap::Type type,
                                          const Date& start,
                                          Integer length,
                                          Rate fixedRate,
                                          Spread spread = 0.0,
                                          BusinessDayConvention convention =
                                              ModifiedFollowing) const {
        Date end = calendar.advance(start, length, Years, convention);
        Schedule fixedSchedule(start, end, 1*Years, calendar, convention, convention,
                               DateGeneration::Backward, false);
        Schedule floatSchedule(start, end, 6*Months, calendar, convention, convention,
                               DateGeneration::Backward, false);
        auto swap = ext::make_shared<VanillaSwap>(
            type, nominal, fixedSchedule, fixedRate, Thirty360(Thirty360::BondBasis),
            floatSchedule, index, spread, index->dayCounter(), ModifiedFollowing);
        swap->setPricingEngine(ext::make_shared<DiscountingSwapEngine>(discountCurve));
        return swap;
    }
};

BOOST_AUTO_TEST_CASE(testSwapsWithForwardingCurve) {
    BOOST_TEST_MESSAGE("Testing tree swap engine with different forwarding and discount curves...");

    ForwardingCurveVars vars;
    auto model = ext::make_shared<HullWhite>(vars.discountCurve, 0.03, 0.01);
    auto engine = ext::make_shared<TreeVanillaSwapEngine>(model, 60);
    Real tolerance = 1.0e-7;

    // seasoned, spot and forward-starting swaps
    for (Integer startMonths : {-15, -3, 0, 7, 24}) {
        Date start = vars.calendar.advance(vars.today, startMonths, Months);
        for (const auto& curve : vars.forwardingCurves) {
            vars.forwardingCurve.linkTo(curve);
            for (Spread spread : {0.0, 0.0050}) {
                // when schedules are not adjusted, payments can take
                // place after the end of the corresponding period
                for (auto convention : {ModifiedFollowing, Unadjusted}) {
                    auto swap = vars.makeSwap(Swap::Payer, start, 5, 0.025, spread, convention);
                    for (const auto& cf : swap->floatingLeg()) {
                        Date fixingDate =
                            ext::dynamic_pointer_cast<FloatingRateCoupon>(cf)->fixingDate();
                        if (fixingDate < vars.today)
                            vars.index->addFixing(fixingDate, 0.0225, true);
                    }
                    Real expected = swap->NPV();
                    swap->setPricingEngine(engine);
                    Real calculated = swap->NPV();
                    if (std::fabs(calculated - expected) > tolerance)
                        BOOST_ERROR("failed to reproduce swap value"
                                    << std::setprecision(10)
                                    << "\n    start date: " << start
                                    << "\n    spread:     " << spread
                                    << "\n    schedule:   " << convention
                                    << "\n    calculated: " << calculated
                                    << "\n    expected:   " << expected);
                }
            }
        }
    }
}

BOOST_AUTO_TEST_CASE(testSwaptionsWithForwardingCurve) {
    BOOST_TEST_MESSAGE(
        "Testing short-rate swaption engines with different forwarding and discount curves...");

    ForwardingCurveVars vars;
    auto hullWhite = ext::make_shared<HullWhite>(vars.discountCurve, 0.03, 0.01);
    auto g2 = ext::make_shared<G2>(vars.discountCurve, 0.05, 0.009, 0.4, 0.006, -0.7);

    struct Case {
        std::string name;
        ext::shared_ptr<PricingEngine> engine, reference;
        Real parityTolerance, tolerance;
    };
    auto fdHullWhite = ext::make_shared<FdHullWhiteSwaptionEngine>(hullWhite, 50, 200);
    auto fdG2 = ext::make_shared<FdG2SwaptionEngine>(g2, 25, 60, 60);
    std::vector<Case> cases = {
        {"Jamshidian", ext::make_shared<JamshidianSwaptionEngine>(hullWhite), fdHullWhite,
         1.0e-4, 0.05},
        {"tree", ext::make_shared<TreeSwaptionEngine>(hullWhite, 100), fdHullWhite, 1.0e-6, 1.5},
        // this engine measures the fixed accruals with the day counter of the curve
        {"G2", ext::make_shared<G2SwaptionEngine>(g2, 6.0, 64), fdG2, 2.5, 2.5}
    };

    Date start = vars.calendar.advance(vars.today, 3, Years);
    auto exercise = ext::make_shared<EuropeanExercise>(start);

    for (const auto& curve : vars.forwardingCurves) {
        vars.forwardingCurve.linkTo(curve);
        Rate atm = vars.makeSwap(Swap::Payer, start, 7, 0.0)->fairRate();
        for (Spread moneyness : {-0.0100, 0.0, 0.0100}) {
            auto payer = vars.makeSwap(Swap::Payer, start, 7, atm + moneyness);
            auto receiver = vars.makeSwap(Swap::Receiver, start, 7, atm + moneyness);
            Real swapValue = vars.makeSwap(Swap::Payer, start, 7, atm + moneyness)->NPV();
            Swaption payerSwaption(payer, exercise), receiverSwaption(receiver, exercise);
            for (const auto& c : cases) {
                payerSwaption.setPricingEngine(c.engine);
                receiverSwaption.setPricingEngine(c.engine);
                Real payerValue = payerSwaption.NPV(), receiverValue = receiverSwaption.NPV();
                if (std::fabs(payerValue - receiverValue - swapValue) > c.parityTolerance)
                    BOOST_ERROR(c.name << " engine: payer - receiver is not the swap value"
                                << std::setprecision(10)
                                << "\n    moneyness: " << moneyness
                                << "\n    payer:     " << payerValue
                                << "\n    receiver:  " << receiverValue
                                << "\n    swap:      " << swapValue);
                payerSwaption.setPricingEngine(c.reference);
                Real expected = payerSwaption.NPV();
                if (std::fabs(payerValue - expected) > c.tolerance)
                    BOOST_ERROR(c.name << " engine: failed to reproduce finite-difference value"
                                << std::setprecision(10)
                                << "\n    moneyness:  " << moneyness
                                << "\n    calculated: " << payerValue
                                << "\n    expected:   " << expected);
            }
        }
    }

    // the engines must react to changes in the forwarding curve
    for (const auto& c : cases) {
        vars.forwardingCurve.linkTo(vars.forwardingCurves[0]);
        Swaption swaption(vars.makeSwap(Swap::Payer, start, 7, 0.03), exercise);
        swaption.setPricingEngine(c.engine);
        Real before = swaption.NPV();
        vars.forwardingCurve.linkTo(vars.forwardingCurves[2]);
        Real after = swaption.NPV();
        // 20 basis points over an annuity of about 5.5 years, times a delta between 0.3 and 0.7
        if (after - before < 30.0 || after - before > 80.0)
            BOOST_ERROR(c.name << " engine: unexpected change after relinking forwarding curve"
                        << "\n    before: " << before
                        << "\n    after:  " << after);
    }
}

BOOST_AUTO_TEST_CASE(testFailedForwardingForecast) {
    BOOST_TEST_MESSAGE("Testing failure to forecast with a supplied forwarding curve...");

    ForwardingCurveVars vars;
    auto model = ext::make_shared<HullWhite>(vars.discountCurve, 0.03, 0.01);
    auto treeSwap = ext::make_shared<TreeVanillaSwapEngine>(model, 60);
    auto treeOption = ext::make_shared<TreeSwaptionEngine>(model, 100);
    auto jamshidian = ext::make_shared<JamshidianSwaptionEngine>(model);
    Date start = vars.calendar.advance(vars.today, 5, Years);
    auto exercise = ext::make_shared<EuropeanExercise>(start);
    auto swap = vars.makeSwap(Swap::Payer, start, 10, 0.03);
    swap->setPricingEngine(treeSwap);
    Swaption swaption(swap, exercise);

    // An unlinked index intentionally uses the model curve.  A linked
    // curve ending before the maturity must not give the same result.
    Real fallback = vars.nominal *
        (vars.discountCurve->discount(start) -
         vars.discountCurve->discount(swap->floatingLeg().back()->date()));
    for (const auto& cf : swap->fixedLeg())
        fallback -= cf->amount() * vars.discountCurve->discount(cf->date());
    QL_CHECK_SMALL(swap->NPV() - fallback, 1.0e-7);

    Swaption receiverOption(vars.makeSwap(Swap::Receiver, start, 10, 0.03), exercise);
    swaption.setPricingEngine(jamshidian);
    receiverOption.setPricingEngine(jamshidian);
    QL_CHECK_SMALL(swaption.NPV() - receiverOption.NPV() - fallback, 1.0e-4);

    // With indexed coupons, the index maturity date can differ from the
    // payment date even when both curves coincide.  Compare to actual
    // cashflows instead of assuming that the unlinked valuation is equal.
    vars.forwardingCurve.linkTo(vars.forwardingCurves[0]);
    swap->setPricingEngine(ext::make_shared<DiscountingSwapEngine>(vars.discountCurve));
    Real linkedValue = swap->NPV();
    swap->setPricingEngine(treeSwap);
    QL_CHECK_SMALL(swap->NPV() - linkedValue, 1.0e-7);
    QL_CHECK_SMALL(swaption.NPV() - receiverOption.NPV() - linkedValue, 1.0e-4);

    auto overnight = ext::make_shared<Estr>(vars.forwardingCurve);
    Schedule schedule(start, vars.calendar.advance(start, 10, Years), 1*Years,
                      vars.calendar, ModifiedFollowing, ModifiedFollowing,
                      DateGeneration::Backward, false);
    auto ois = ext::make_shared<OvernightIndexedSwap>(
        Swap::Payer, vars.nominal, schedule, 0.03, Actual360(), overnight);
    Swaption oisOption(ois, exercise);
    oisOption.setPricingEngine(treeOption);
    BOOST_CHECK(std::isfinite(oisOption.NPV()));

    auto shortCurve = ext::make_shared<ZeroCurve>(
        std::vector<Date>{vars.today, vars.today + 10*Years},
        std::vector<Rate>{0.02, 0.03}, vars.dayCounter);
    vars.forwardingCurve.linkTo(shortCurve);
    BOOST_CHECK_THROW(swap->NPV(), Error);
    BOOST_CHECK_THROW(swaption.NPV(), Error);
    swaption.setPricingEngine(treeOption);
    BOOST_CHECK_THROW(swaption.NPV(), Error);
    BOOST_CHECK_THROW(oisOption.NPV(), Error);

    // The same curve becomes usable when extrapolation is explicitly allowed.
    shortCurve->enableExtrapolation();
    swaption.recalculate();
    BOOST_CHECK(std::isfinite(swaption.NPV()));

    // A coupon can start in the future and still require a historical fixing.
    vars.forwardingCurve.linkTo(vars.forwardingCurves[0]);
    vars.index->clearFixings();
    Date nearStart = vars.calendar.advance(vars.today, 1, Days);
    auto nearSwap = vars.makeSwap(Swap::Payer, nearStart, 5, 0.03);
    auto firstCoupon =
        ext::dynamic_pointer_cast<FloatingRateCoupon>(nearSwap->floatingLeg().front());
    BOOST_REQUIRE(firstCoupon->fixingDate() < vars.today);
    nearSwap->setPricingEngine(treeSwap);
    BOOST_CHECK_THROW(nearSwap->NPV(), Error);
    vars.index->addFixing(firstCoupon->fixingDate(), 0.025);
    BOOST_CHECK(std::isfinite(nearSwap->NPV()));
}

BOOST_AUTO_TEST_CASE(testTreeSwaptionWithMissingEarlyFixing) {
    BOOST_TEST_MESSAGE("Testing tree swaptions with missing fixings before exercise...");

    ForwardingCurveVars vars;
    vars.forwardingCurve.linkTo(vars.forwardingCurves[3]);
    vars.index->clearFixings();
    Date start = vars.calendar.advance(vars.today, 1, Days);
    auto swap = vars.makeSwap(Swap::Payer, start, 5, 0.03);
    auto firstCoupon =
        ext::dynamic_pointer_cast<FloatingRateCoupon>(swap->floatingLeg().front());
    BOOST_REQUIRE(firstCoupon->fixingDate() < vars.today);
    auto model = ext::make_shared<HullWhite>(vars.discountCurve, 0.03, 0.01);
    auto engine = ext::make_shared<TreeSwaptionEngine>(model, 100);

    // The first coupon is outside the exercise payoff, both when its reset
    // is well before exercise and when it is snapped to exercise (post).
    const std::vector<ext::shared_ptr<Exercise>> exercises = {
        ext::make_shared<EuropeanExercise>(start + 14),
        ext::make_shared<EuropeanExercise>(start + 1),
        // An expired Bermudan exercise must not determine the cutoff.
        ext::make_shared<BermudanExercise>(
            std::vector<Date>{vars.today - 1*Months, start + 14, start + 1*Years})};
    for (const auto& exercise : exercises) {
        Swaption option(swap, exercise);
        option.setPricingEngine(engine);
        vars.index->addFixing(firstCoupon->fixingDate(), 0.025);
        Real expected = option.NPV();
        BOOST_REQUIRE(expected > 0.0);
        vars.index->clearFixings();
        QL_CHECK_SMALL(option.NPV() - expected, 1.0e-10);
    }

    // A coupon included at exercise still needs its historical fixing.
    Swaption option(swap, ext::make_shared<EuropeanExercise>(start));
    option.setPricingEngine(engine);
    BOOST_CHECK_THROW(option.NPV(), Error);
    vars.index->addFixing(firstCoupon->fixingDate(), 0.025);
    Real before = option.NPV();
    BOOST_CHECK(std::isfinite(before));
    vars.index->addFixing(firstCoupon->fixingDate(), 0.035, true);
    BOOST_CHECK(option.NPV() > before);
}

BOOST_AUTO_TEST_CASE(testG2SpreadWithForwardingCurve) {
    BOOST_TEST_MESSAGE("Testing G2 swaptions with a floating-leg spread...");

    ForwardingCurveVars vars;
    auto model = ext::make_shared<G2>(vars.discountCurve, 0.05, 0.009, 0.4, 0.006, -0.7);
    auto engine = ext::make_shared<G2SwaptionEngine>(model, 6.0, 64);
    auto reference = ext::make_shared<FdG2SwaptionEngine>(model, 25, 60, 60);
    Date start = vars.calendar.advance(vars.today, 3, Years);
    auto exercise = ext::make_shared<EuropeanExercise>(start);
    for (const auto& curve : {vars.forwardingCurves[0], vars.forwardingCurves[3]}) {
        vars.forwardingCurve.linkTo(curve);
        for (Spread spread : {-0.0050, 0.0050}) {
            Rate strike = vars.makeSwap(Swap::Payer, start, 7, 0.0, spread)->fairRate();
            auto payer = vars.makeSwap(Swap::Payer, start, 7, strike, spread);
            auto receiver = vars.makeSwap(Swap::Receiver, start, 7, strike, spread);
            Real swapValue = payer->NPV();
            Swaption payerOption(payer, exercise), receiverOption(receiver, exercise);
            payerOption.setPricingEngine(engine);
            receiverOption.setPricingEngine(engine);
            Real payerValue = payerOption.NPV();
            QL_CHECK_SMALL(payerValue - receiverOption.NPV() - swapValue, 2.5);
            payerOption.setPricingEngine(reference);
            QL_CHECK_SMALL(payerValue - payerOption.NPV(), 2.5);
        }
    }
}

BOOST_AUTO_TEST_CASE(testJamshidianWithDelayedPayments) {
    BOOST_TEST_MESSAGE("Testing Jamshidian swaptions with payments after accrual end...");

    ForwardingCurveVars vars;
    vars.forwardingCurve.linkTo(vars.forwardingCurves[3]);
    auto model = ext::make_shared<HullWhite>(vars.discountCurve, 0.03, 0.01);
    auto engine = ext::make_shared<JamshidianSwaptionEngine>(model);
    Date start = vars.calendar.advance(vars.today, 3, Years);
    auto exercise = ext::make_shared<EuropeanExercise>(start);
    Rate strike = vars.makeSwap(Swap::Payer, start, 7, 0.0, 0.0, Unadjusted)->fairRate();
    auto payer = vars.makeSwap(Swap::Payer, start, 7, strike, 0.0, Unadjusted);
    auto receiver = vars.makeSwap(Swap::Receiver, start, 7, strike, 0.0, Unadjusted);
    bool delayedPayment = false;
    for (Size i = 0; i+1 < payer->floatingLeg().size(); ++i) {
        auto coupon = ext::dynamic_pointer_cast<FloatingRateCoupon>(payer->floatingLeg()[i]);
        delayedPayment |= coupon->date() > coupon->accrualEndDate();
    }
    BOOST_REQUIRE(delayedPayment);
    Real swapValue = payer->NPV();
    Swaption payerOption(payer, exercise), receiverOption(receiver, exercise);
    payerOption.setPricingEngine(engine);
    receiverOption.setPricingEngine(engine);
    // Put-call parity is independent of the model's decomposition.
    QL_CHECK_SMALL(payerOption.NPV() - receiverOption.NPV() - swapValue, 1.0e-4);
}

BOOST_AUTO_TEST_CASE(testCalibrationWithForwardingCurve) {
    BOOST_TEST_MESSAGE(
        "Testing Hull-White calibration with different forwarding and discount curves...");

    // The market quotes are normal volatilities and the discount curve
    // doesn't change, so a parallel shift between the two curves can
    // hardly affect the volatility of the model.

    ForwardingCurveVars vars;
    auto calibratedSigma = [&](const ext::shared_ptr<YieldTermStructure>& curve) -> Real {
        vars.forwardingCurve.linkTo(curve);
        auto model = ext::make_shared<HullWhite>(vars.discountCurve, 0.03, 0.01);
        auto engine = ext::make_shared<JamshidianSwaptionEngine>(model);
        auto volatility = makeQuoteHandle(0.0070);
        std::vector<ext::shared_ptr<CalibrationHelper>> helpers;
        for (Integer i = 1; i < 10; ++i) {
            auto helper = ext::make_shared<SwaptionHelper>(
                i*Years, (10 - i)*Years, volatility, vars.index, 1*Years,
                Thirty360(Thirty360::BondBasis), vars.index->dayCounter(), vars.discountCurve,
                BlackCalibrationHelper::PriceError, Null<Real>(), 1.0, Normal);
            helper->setPricingEngine(engine);
            helpers.push_back(helper);
        }
        LevenbergMarquardt optimizer(1.0e-8, 1.0e-8, 1.0e-8);
        EndCriteria endCriteria(1000, 100, 1.0e-8, 1.0e-8, 1.0e-8);
        model->calibrate(helpers, optimizer, endCriteria, NoConstraint(), {}, {true, false});
        return model->sigma();
    };

    Real expected = calibratedSigma(vars.forwardingCurves[0]);
    for (Size i = 1; i < vars.forwardingCurves.size(); ++i) {
        Real calculated = calibratedSigma(vars.forwardingCurves[i]);
        if (std::fabs(calculated - expected) > 2.0e-5)
            BOOST_ERROR("calibrated volatility depends on the forwarding curve"
                        << "\n    single curve: " << expected
                        << "\n    two curves:   " << calculated);
    }
}

BOOST_AUTO_TEST_SUITE_END()

BOOST_AUTO_TEST_SUITE_END()
