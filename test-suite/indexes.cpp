/* -*- mode: c++; tab-width: 4; indent-tabs-mode: nil; c-basic-offset: 4 -*- */

/*
 Copyright (C) 2020 StatPro Italia srl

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
#include <ql/currencies/asia.hpp>
#include <ql/currencies/europe.hpp>
#include <ql/currencies/oceania.hpp>
#include <ql/indexes/bmaindex.hpp>
#include <ql/indexes/ibor/bbsw.hpp>
#include <ql/indexes/ibor/cdi.hpp>
#include <ql/indexes/ibor/corra.hpp>
#include <ql/indexes/ibor/custom.hpp>
#include <ql/indexes/ibor/euribor.hpp>
#include <ql/indexes/ibor/krwcd.hpp>
#include <ql/indexes/ibor/shir.hpp>
#include <ql/indexes/ibor/sonia.hpp>
#include <ql/instruments/makeois.hpp>
#include <ql/quotes/simplequote.hpp>
#include <ql/termstructures/yield/flatforward.hpp>
#include <ql/time/calendars/australia.hpp>
#include <ql/time/calendars/bespokecalendar.hpp>
#include <ql/time/calendars/brazil.hpp>
#include <ql/time/calendars/israel.hpp>
#include <ql/time/calendars/southkorea.hpp>
#include <ql/time/calendars/target.hpp>
#include <ql/time/daycounters/actual360.hpp>
#include <ql/time/daycounters/actual365fixed.hpp>
#include <ql/utilities/dataformatters.hpp>
#include <boost/algorithm/string/case_conv.hpp>

using namespace QuantLib;
using namespace boost::unit_test_framework;

BOOST_FIXTURE_TEST_SUITE(QuantLibTests, TopLevelFixture)

BOOST_AUTO_TEST_SUITE(IndexTests)

BOOST_AUTO_TEST_CASE(testFixingObservability) {
    BOOST_TEST_MESSAGE("Testing observability of index fixings...");

    ext::shared_ptr<InterestRateIndex> i1 = ext::make_shared<Euribor6M>();
    ext::shared_ptr<InterestRateIndex> i2 = ext::make_shared<BMAIndex>();

    Flag f1;
    f1.registerWith(i1);
    f1.lower();

    Flag f2;
    f2.registerWith(i2);
    f2.lower();

    Date today = Date::todaysDate();

    ext::shared_ptr<Index> euribor = ext::make_shared<Euribor6M>();

    Date d1 = today;
    while (!euribor->isValidFixingDate(d1))
        d1++;

    euribor->addFixing(d1, -0.003);
    if (!f1.isUp())
        BOOST_FAIL("Observer was not notified of added Euribor fixing");

    ext::shared_ptr<Index> bma = ext::make_shared<BMAIndex>();

    Date d2 = today;
    while (!bma->isValidFixingDate(d2))
        d2++;

    bma->addFixing(d2, 0.01);
    if (!f2.isUp())
        BOOST_FAIL("Observer was not notified of added BMA fixing");
}

BOOST_AUTO_TEST_CASE(testCaseInsensitiveFixingNames) {
    BOOST_TEST_MESSAGE("Testing that stored fixings are shared between names differing by case...");

    auto makeIndex = [](const std::string& familyName) {
        return ext::make_shared<IborIndex>(familyName, 3 * Months, 2, EURCurrency(), TARGET(),
                                           ModifiedFollowing, false, Actual360());
    };

    auto index = makeIndex("Foo-Bar1");
    Date d = index->fixingCalendar().adjust(Settings::instance().evaluationDate());
    index->addFixing(d, 0.01);

    for (const auto* name : {"Foo-Bar1", "foo-bar1", "FOO-BAR1", "fOO-bAR1"})
        BOOST_CHECK_MESSAGE(makeIndex(name)->hasHistoricalFixing(d),
                            "fixing stored for Foo-Bar1 not found for " << name);

    // different at the start, in the middle, at the end; shorter; longer;
    // characters between upper and lower case in the ASCII table
    for (const auto* name :
         {"goo-Bar1", "Foo-Car1", "Foo-Bar2", "Foo-Bar", "Foo-Bar11", "Foo_Bar1"})
        BOOST_CHECK_MESSAGE(!makeIndex(name)->hasHistoricalFixing(d),
                            "fixing stored for Foo-Bar1 also found for " << name);

    // same storage, whatever the case used for writing
    makeIndex("FOO-BAR1")->addFixing(index->fixingCalendar().advance(d, -1, Days), 0.02);
    BOOST_CHECK_EQUAL(index->timeSeries().size(), 2U);

    makeIndex("foo-bar1")->clearFixings();
    BOOST_CHECK(!index->hasHistoricalFixing(d));
}

BOOST_AUTO_TEST_CASE(testFixingHasHistoricalFixing) {
    BOOST_TEST_MESSAGE("Testing if index has historical fixings...");

    auto testCase = [](const std::string& indexName, const bool& expected, const bool& testResult) {
        if (expected != testResult) {
            BOOST_FAIL("Historical fixing " << (testResult ? "" : "not ") << "found for "
                                            << indexName << ".");
        }
    };

    std::string name;
    auto fixingFound = true;
    auto fixingNotFound = false;

    auto euribor3M = ext::make_shared<Euribor3M>();
    auto euribor6M = ext::make_shared<Euribor6M>();
    auto euribor6M_a = ext::make_shared<Euribor6M>();

    Date today = Settings::instance().evaluationDate();
    while (!euribor6M->isValidFixingDate(today))
        today--;

    euribor6M->addFixing(today, 0.01);

    name = euribor3M->name();
    testCase(name, fixingNotFound, euribor3M->hasHistoricalFixing(today));

    name = euribor6M->name();
    testCase(name, fixingFound, euribor6M->hasHistoricalFixing(today));
    testCase(name, fixingFound, euribor6M_a->hasHistoricalFixing(today));

    IndexManager::instance().clearHistories();

    name = euribor3M->name();
    testCase(name, fixingNotFound, euribor3M->hasHistoricalFixing(today));

    name = euribor6M->name();
    testCase(name, fixingNotFound, euribor6M->hasHistoricalFixing(today));
    testCase(name, fixingNotFound, euribor6M_a->hasHistoricalFixing(today));
}

BOOST_AUTO_TEST_CASE(testTenorNormalization) {
    BOOST_TEST_MESSAGE("Testing that interest-rate index tenor is normalized correctly...");

    auto i12m = IborIndex("foo", 12*Months, 2, Currency(),
                          TARGET(), Following, false, Actual360());
    auto i1y = IborIndex("foo", 1*Years, 2, Currency(),
                         TARGET(), Following, false, Actual360());

    if (i12m.name() != i1y.name())
        BOOST_ERROR("12M index and 1Y index yield different names");


    auto i6d = IborIndex("foo", 6*Days, 2, Currency(),
                         TARGET(), Following, false, Actual360());
    auto i7d = IborIndex("foo", 7*Days, 2, Currency(),
                         TARGET(), Following, false, Actual360());

    Date testDate(28, April, 2023);
    Date maturity6d = i6d.maturityDate(testDate);
    Date maturity7d = i7d.maturityDate(testDate);

    if (maturity6d >= maturity7d) {
        BOOST_ERROR("inconsistent maturity dates and tenors"
                    << "\n  maturity date for 6-days index: " << maturity6d
                    << "\n  maturity date for 7-days index: " << maturity7d);
    }
}

BOOST_AUTO_TEST_CASE(testCustomIborIndex) {
    BOOST_TEST_MESSAGE("Testing CustomIborIndex...");

    auto fixCal = BespokeCalendar("Fixings");
    fixCal.addHoliday(Date(8, January, 2025));

    auto valCal = BespokeCalendar("Value");
    valCal.addHoliday(Date(21, January, 2025));

    auto matCal = BespokeCalendar("Maturity");
    matCal.addHoliday(Date(7, January, 2025));
    matCal.addHoliday(Date(15, January, 2025));
    matCal.addHoliday(Date(23, April, 2025));
    matCal.addHoliday(Date(30, April, 2025));

    auto ibor = CustomIborIndex(
        "Custom Ibor", 3*Months, 2, Currency(), fixCal, valCal, matCal, // NOLINT(cppcoreguidelines-slicing)
        ModifiedFollowing, true, Actual360()
    );
    auto iborClone = ibor.clone(Handle<YieldTermStructure>());

    for (IborIndex* index : {static_cast<IborIndex*>(&ibor), iborClone.get()}) {
        auto* as_custom = dynamic_cast<CustomIborIndex*>(index);
        BOOST_CHECK_EQUAL(index->fixingCalendar(), fixCal);
        BOOST_CHECK_EQUAL(as_custom->valueCalendar(), valCal);
        BOOST_CHECK_EQUAL(as_custom->maturityCalendar(), matCal);

        BOOST_CHECK_EXCEPTION(
            index->valueDate(Date(8, January, 2025)), Error,
            ExpectedErrorMessage("Fixing date January 8th, 2025 is not valid"));

        BOOST_CHECK_EQUAL(index->valueDate(Date(7, January, 2025)),
                          Date(9, January, 2025));
        BOOST_CHECK_EQUAL(index->valueDate(Date(13, January, 2025)),
                          Date(16, January, 2025));
        BOOST_CHECK_EQUAL(index->valueDate(Date(20, January, 2025)),
                          Date(23, January, 2025));

        BOOST_CHECK_EQUAL(index->fixingDate(Date(23, January, 2025)),
                          Date(20, January, 2025));
        BOOST_CHECK_EQUAL(index->fixingDate(Date(16, January, 2025)),
                          Date(14, January, 2025));
        BOOST_CHECK_EQUAL(index->fixingDate(Date(10, January, 2025)),
                          Date(7, January, 2025));

        BOOST_CHECK_EQUAL(index->maturityDate(Date(23, January, 2025)),
                          Date(24, April, 2025));
        BOOST_CHECK_EQUAL(index->maturityDate(Date(30, January, 2025)),
                          Date(29, April, 2025));
        BOOST_CHECK_EQUAL(index->maturityDate(Date(28, February, 2025)),
                          Date(31, May, 2025));
    }
}

BOOST_AUTO_TEST_CASE(testCdiIndex) {
    BOOST_TEST_MESSAGE("Testing Brazil CDI forecastFixing...");
    Date today = Settings::instance().evaluationDate();
    auto flatRate = ext::make_shared<SimpleQuote>(0.05);
    Handle<YieldTermStructure> ts(
        ext::make_shared<FlatForward>(today, Handle<Quote>(flatRate), Business252()));


    auto cdi = ext::make_shared<Cdi>(ts);
    auto testFixingDate = Brazil(Brazil::Settlement).advance(today, Period(1, Months));
    auto forecast = cdi->forecastFixing(testFixingDate);

    DiscountFactor discountStart = ts->discount(testFixingDate);
    DiscountFactor discountEnd = ts->discount(
        Brazil(Brazil::Settlement).advance(testFixingDate, Period(1, Days)));
    
    auto approx = pow(discountStart / discountEnd, 252.0) - 1.0;
    QL_ASSERT(std::fabs(0.05127 - forecast) < 1e-5, "discrepancy in fixing forecast computation\n");
    QL_ASSERT(std::fabs(approx - forecast) < 1e-6, "discrepancy in fixing forecast computation with approximation\n");
}

BOOST_AUTO_TEST_CASE(testCdiClone) {
    BOOST_TEST_MESSAGE("Testing CDI forecast fixings after cloning onto a different curve...");

    const Date today = Settings::instance().evaluationDate();
    const Business252 dayCounter;
    const Handle<YieldTermStructure> originalCurve(
        ext::make_shared<FlatForward>(today, 0.04, dayCounter));
    const Handle<YieldTermStructure> replacementCurve(
        ext::make_shared<FlatForward>(today, 0.10, dayCounter));
    const Cdi original(originalCurve), expected(replacementCurve);
    const Date fixingDate = original.fixingCalendar().advance(today, 1, Days);

    const auto cloned = original.clone(replacementCurve);
    QL_CHECK_SMALL(cloned->fixing(fixingDate) - expected.fixing(fixingDate), 1.0e-12);
}

BOOST_AUTO_TEST_CASE(testSoniaAndCorraClones) {
    BOOST_TEST_MESSAGE("Testing OIS settlement with cloned Sonia and Corra indices...");

    const Date today(3, June, 2024);
    Settings::instance().evaluationDate() = today;
    const Handle<YieldTermStructure> curve(
        ext::make_shared<FlatForward>(today, 0.04, Actual365Fixed()));

    auto checkClone = [&](const OvernightIndex& index, const Date& expectedStart) {
        BOOST_TEST_CONTEXT(index.familyName()) {
            const auto clone = ext::dynamic_pointer_cast<OvernightIndex>(index.clone(curve));
            BOOST_REQUIRE(clone);
            BOOST_CHECK(clone->forwardingTermStructure() == curve);

            const ext::shared_ptr<OvernightIndexedSwap> swap =
                MakeOIS(1 * Years, clone).withFixedRate(0.04);
            BOOST_CHECK_EQUAL(swap->startDate(), expectedStart);
        }
    };

    checkClone(Sonia(), today);
    checkClone(Corra(), Date(4, June, 2024));
}

BOOST_AUTO_TEST_CASE(testShirIndex) {
    BOOST_TEST_MESSAGE("Testing Shir index...");

    auto shir = ext::make_shared<Shir>();

    BOOST_CHECK_EQUAL(shir->familyName(), "Shir");
    BOOST_CHECK_EQUAL(shir->fixingDays(), 0);
    BOOST_CHECK(shir->currency() == ILSCurrency());
    BOOST_CHECK(shir->fixingCalendar() == Israel(Israel::SHIR));
    BOOST_CHECK(shir->dayCounter() == Actual365Fixed());
}

BOOST_AUTO_TEST_CASE(testKrwCdIndex) {
    BOOST_TEST_MESSAGE("Testing KRW CD index...");

    auto cd = ext::make_shared<KrwCd91D>();

    BOOST_CHECK_EQUAL(cd->familyName(), "KRW-CD");
    BOOST_CHECK_EQUAL(cd->tenor(), Period(13, Weeks));
    BOOST_CHECK_EQUAL(cd->fixingDays(), 1);
    BOOST_CHECK(cd->currency() == KRWCurrency());
    BOOST_CHECK(cd->fixingCalendar() == SouthKorea(SouthKorea::Settlement));
    BOOST_CHECK(cd->dayCounter() == Actual365Fixed());
    BOOST_CHECK_EQUAL(cd->businessDayConvention(), ModifiedFollowing);
    BOOST_CHECK(!cd->endOfMonth());

    // fixing one Seoul business day before the value date,
    // skipping the 2026 Chuseok holidays (24-26 September)
    BOOST_CHECK_EQUAL(cd->fixingDate(Date(28, September, 2026)),
                      Date(23, September, 2026));
    BOOST_CHECK_EQUAL(cd->valueDate(Date(23, September, 2026)),
                      Date(28, September, 2026));

    // the maturity is 91 calendar days after the value date,
    // not three months (which would give 11 March here)
    BOOST_CHECK_EQUAL(cd->maturityDate(Date(11, December, 2026)),
                      Date(12, March, 2027));

    // 91 days after 30 November 2026 is 1 March 2027,
    // Independence Day: the maturity rolls to the next business day
    BOOST_CHECK_EQUAL(cd->maturityDate(Date(30, November, 2026)),
                      Date(2, March, 2027));
}

BOOST_AUTO_TEST_CASE(testBbswIndex) {
    BOOST_TEST_MESSAGE("Testing Bbsw index...");

    auto bbsw6m = ext::make_shared<Bbsw6M>();

    BOOST_CHECK_EQUAL(bbsw6m->familyName(), "Bbsw");
    BOOST_CHECK_EQUAL(bbsw6m->fixingDays(), 0);
    BOOST_CHECK(bbsw6m->currency() == AUDCurrency());
    BOOST_CHECK(bbsw6m->fixingCalendar() == Australia());
    BOOST_CHECK_EQUAL(bbsw6m->businessDayConvention(), ModifiedFollowing);
    BOOST_CHECK(bbsw6m->endOfMonth());
    BOOST_CHECK(bbsw6m->dayCounter() == Actual365Fixed());

    // 15 Aug 2027 is a Sunday; ModifiedFollowing rolls forward to Monday 16 Aug 2027
    // (HalfMonthModifiedFollowing would have rolled back to Friday 13 Aug 2027).
    BOOST_CHECK_EQUAL(bbsw6m->maturityDate(Date(15, February, 2027)),
                      Date(16, August, 2027));
}

BOOST_AUTO_TEST_SUITE_END()

BOOST_AUTO_TEST_SUITE_END()
