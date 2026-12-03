/* -*- mode: c++; tab-width: 4; indent-tabs-mode: nil; c-basic-offset: 4 -*- */

/*
 Copyright (C) 2026 SoftSolutions! srl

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
#include <ql/math/interpolations/cubicinterpolation.hpp>
#include <ql/math/interpolations/linearinterpolation.hpp>
#include <ql/quotes/simplequote.hpp>
#include <ql/termstructures/yield/interpolatedsimplezerocurve.hpp>
#include <ql/termstructures/yield/quotedzerocurve.hpp>
#include <ql/termstructures/yield/zerocurve.hpp>
#include <ql/time/daycounters/actual365fixed.hpp>

using namespace QuantLib;
using namespace boost::unit_test_framework;

BOOST_FIXTURE_TEST_SUITE(QuantLibTests, TopLevelFixture)

BOOST_AUTO_TEST_SUITE(QuotedZeroCurveTests)

namespace {

    typedef QuotedZeroCurve<ZeroYield, Linear> LinearZeroCurve;

    struct CommonVars {
        Date today = Settings::instance().evaluationDate();
        DayCounter dayCounter = Actual365Fixed();
        std::vector<Date> dates = {today + 1 * Years, today + 2 * Years,
                                   today + 5 * Years, today + 10 * Years};
        std::vector<Rate> rates = {0.020, 0.025, 0.030, 0.035};
        std::vector<ext::shared_ptr<SimpleQuote>> quotes;
        std::vector<Handle<Quote>> handles;

        CommonVars() {
            for (Rate r : rates) {
                quotes.push_back(ext::make_shared<SimpleQuote>(r));
                handles.emplace_back(quotes.back());
            }
        }
    };

    template <class Traits, class Interpolator>
    void checkQuotedRates(Compounding compounding, Frequency frequency,
                          const Interpolator& interpolator = {}) {
        CommonVars vars;
        QuotedZeroCurve<Traits, Interpolator> curve(vars.today, vars.dates, vars.handles,
                                                    vars.dayCounter, compounding, frequency,
                                                    interpolator);
        for (Size i = 0; i < vars.dates.size(); ++i) {
            Rate rate = curve.zeroRate(vars.dates[i], vars.dayCounter, compounding, frequency)
                            .rate();
            QL_CHECK_SMALL(rate - vars.rates[i], 1.0e-12);
        }
    }

}

BOOST_AUTO_TEST_CASE(testQuotedRates) {
    BOOST_TEST_MESSAGE("Testing that quoted zero curves reproduce the quoted rates...");

    checkQuotedRates<ZeroYield, Linear>(Continuous, Annual);
    checkQuotedRates<ZeroYield, Cubic>(Compounded, Annual);
    checkQuotedRates<SimpleZeroYield, Linear>(Continuous, Annual);
    checkQuotedRates<SimpleZeroYield, Linear>(Simple, Annual);
}

BOOST_AUTO_TEST_CASE(testConsistencyWithInterpolatedCurve) {
    BOOST_TEST_MESSAGE("Testing quoted zero curves against interpolated zero curves...");

    // with quotes in the curve's own compounding, the nodes are the quotes,
    // and the reference node takes the value of the first pillar
    CommonVars vars;
    std::vector<Date> dates = vars.dates;
    dates.insert(dates.begin(), vars.today);
    std::vector<Rate> rates = vars.rates;
    rates.insert(rates.begin(), vars.rates.front());

    QuotedZeroCurve<ZeroYield, Cubic> quoted(vars.today, vars.dates, vars.handles,
                                             vars.dayCounter);
    InterpolatedZeroCurve<Cubic> expected(dates, rates, vars.dayCounter);

    QuotedZeroCurve<SimpleZeroYield, Linear> quotedSimple(vars.today, vars.dates, vars.handles,
                                                          vars.dayCounter, Simple);
    InterpolatedSimpleZeroCurve<Linear> expectedSimple(dates, rates, vars.dayCounter);

    quoted.enableExtrapolation();
    expected.enableExtrapolation();
    quotedSimple.enableExtrapolation();
    expectedSimple.enableExtrapolation();

    // before, between and after the pillars
    for (Time t : std::vector<Time>{0.5, 1.5, 3.0, 7.5, 12.0, 20.0}) {
        QL_CHECK_SMALL(quoted.discount(t) - expected.discount(t), 1.0e-14);
        QL_CHECK_SMALL(quotedSimple.discount(t) - expectedSimple.discount(t), 1.0e-14);
    }
}

BOOST_AUTO_TEST_CASE(testObservability) {
    BOOST_TEST_MESSAGE("Testing observability of quoted zero curves...");

    CommonVars vars;
    auto curve = ext::make_shared<LinearZeroCurve>(vars.today, vars.dates, vars.handles,
                                                   vars.dayCounter);
    curve->discount(1.0);

    Flag flag;
    flag.registerWith(curve);
    vars.quotes[2]->setValue(0.032);

    if (!flag.isUp())
        BOOST_ERROR("Observer was not notified of quote change");

    Rate rate = curve->zeroRate(vars.dates[2], vars.dayCounter, Continuous).rate();
    QL_CHECK_SMALL(rate - 0.032, 1.0e-12);
}

BOOST_AUTO_TEST_CASE(testPillarHandling) {
    BOOST_TEST_MESSAGE("Testing pillar handling in quoted zero curves...");

    CommonVars vars;
    LinearZeroCurve reference(vars.today, vars.dates, vars.handles, vars.dayCounter);

    // pillars are sorted
    std::vector<Date> dates = {vars.dates[2], vars.dates[0], vars.dates[3], vars.dates[1]};
    std::vector<Handle<Quote>> handles = {vars.handles[2], vars.handles[0], vars.handles[3],
                                          vars.handles[1]};
    LinearZeroCurve unsorted(vars.today, dates, handles, vars.dayCounter);
    for (Time t : std::vector<Time>{0.5, 3.0, 7.5})
        QL_CHECK_SMALL(unsorted.discount(t) - reference.discount(t), 1.0e-15);

    // pillars on or before the reference date are ignored
    dates = vars.dates;
    dates.insert(dates.begin(), vars.today);
    handles = vars.handles;
    handles.insert(handles.begin(), Handle<Quote>(ext::make_shared<SimpleQuote>(0.10)));
    LinearZeroCurve expired(vars.today, dates, handles, vars.dayCounter);
    BOOST_CHECK(expired.dates() == reference.dates());
    for (Time t : std::vector<Time>{0.5, 3.0, 7.5})
        QL_CHECK_SMALL(expired.discount(t) - reference.discount(t), 1.0e-15);

    // invalid inputs
    dates = {vars.dates[0], vars.dates[0]};
    handles = {vars.handles[0], vars.handles[1]};
    // duplicate pillars
    BOOST_CHECK_THROW(LinearZeroCurve(vars.today, dates, handles, vars.dayCounter), Error);
    // no pillar after the reference date
    BOOST_CHECK_THROW(LinearZeroCurve(vars.today, {vars.today}, {vars.handles[0]},
                                      vars.dayCounter),
                      Error);
    // dates and quotes of different sizes
    BOOST_CHECK_THROW(LinearZeroCurve(vars.today, vars.dates, {vars.handles[0]}, vars.dayCounter),
                      Error);
    // invalid quote
    vars.quotes[1]->setValue(Null<Real>());
    BOOST_CHECK_THROW(reference.discount(1.0), Error);
}

BOOST_AUTO_TEST_SUITE_END()

BOOST_AUTO_TEST_SUITE_END()
