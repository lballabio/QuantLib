/* -*- mode: c++; tab-width: 4; indent-tabs-mode: nil; c-basic-offset: 4 -*- */

/*
 Copyright (C) 2026 losterbr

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
#include <ql/currencies/america.hpp>
#include <ql/currencies/europe.hpp>
#include <ql/currencies/exchangeratemanager.hpp>
#include <ql/errors.hpp>
#include <ql/experimental/commodities/commoditysettings.hpp>
#include <ql/experimental/commodities/energybasisswap.hpp>
#include <ql/experimental/commodities/energyfuture.hpp>
#include <ql/experimental/commodities/energyvanillaswap.hpp>
#include <ql/experimental/commodities/petroleumunitsofmeasure.hpp>
#include <ql/experimental/commodities/unitofmeasureconversionmanager.hpp>
#include <ql/termstructures/yield/flatforward.hpp>
#include <ql/time/calendars/nullcalendar.hpp>
#include <ql/time/daycounters/actual365fixed.hpp>
#include <map>
#include <string>
#include <vector>

using namespace QuantLib;
using namespace boost::unit_test_framework;

namespace EnergyBasisSwapTest {

    struct InconsistentConversionPaths {
        UnitOfMeasure source{"Energy path source", "energy-path-source", UnitOfMeasure::Volume};
        UnitOfMeasure target{"Energy path target", "energy-path-target", UnitOfMeasure::Volume};

        InconsistentConversionPaths() {
            UnitOfMeasure upper("Energy path upper", "energy-path-upper", UnitOfMeasure::Volume);
            UnitOfMeasure lower("Energy path lower", "energy-path-lower", UnitOfMeasure::Volume);
            auto& manager = UnitOfMeasureConversionManager::instance();
            CommodityType commodityType = NullCommodityType();
            manager.add(UnitOfMeasureConversion(commodityType, source, upper, 2.0));
            manager.add(UnitOfMeasureConversion(commodityType, lower, target, 7.0));
            manager.add(UnitOfMeasureConversion(commodityType, upper, target, 3.0));
            manager.add(UnitOfMeasureConversion(commodityType, source, lower, 4.0));
        }
    };

    class SavedCommoditySettings {
      public:
        SavedCommoditySettings()
        : currency_(CommoditySettings::instance().currency()),
          unitOfMeasure_(CommoditySettings::instance().unitOfMeasure()) {}

        ~SavedCommoditySettings() {
            CommoditySettings::instance().currency() = currency_;
            CommoditySettings::instance().unitOfMeasure() = unitOfMeasure_;
        }

      private:
        Currency currency_;
        UnitOfMeasure unitOfMeasure_;
    };

    class EnergyBasisSwapTestFixture : public TopLevelFixture {
      public:
        EnergyBasisSwapTestFixture()
        : evaluationDate_(2, January, 2025), calendar_(NullCalendar()),
          commodityType_(NullCommodityType()) {
            Settings::instance().evaluationDate() = evaluationDate_;
            CommoditySettings::instance().currency() = USDCurrency();
            CommoditySettings::instance().unitOfMeasure() = BarrelUnitOfMeasure();
        }

        ext::shared_ptr<CommodityIndex> makeIndex(
            const std::string& name,
            const Currency& currency,
            const UnitOfMeasure& unitOfMeasure,
            std::vector<Date> dates,
            std::vector<Real> prices) const {
            auto curve = ext::make_shared<CommodityCurve>(
                name, commodityType_, currency, unitOfMeasure, calendar_, dates, prices);
            auto index = ext::make_shared<CommodityIndex>(
                name, commodityType_, currency, unitOfMeasure, calendar_, 1.0, curve,
                ext::shared_ptr<ExchangeContracts>(), 0);
            index->addFixing(evaluationDate_, prices.front());
            return index;
        }

        PricingPeriods periods(
            const Date& startDate,
            const Date& endDate,
            const Date& paymentDate,
            const Quantity& quantity) const {
            return {ext::make_shared<PricingPeriod>(
                startDate, endDate, paymentDate, quantity)};
        }

        CommodityUnitCost noBasis(
            const UnitOfMeasure& unitOfMeasure = BarrelUnitOfMeasure()) const {
            return CommodityUnitCost(Money(0.0, USDCurrency()), unitOfMeasure);
        }

        Handle<YieldTermStructure> flatCurve(Rate rate) const {
            ext::shared_ptr<YieldTermStructure> curve =
                ext::make_shared<FlatForward>(evaluationDate_, rate, Actual365Fixed());
            return Handle<YieldTermStructure>(curve);
        }

        ext::shared_ptr<YieldTermStructure> flatCurvePtr(Rate rate) const {
            return ext::make_shared<FlatForward>(evaluationDate_, rate, Actual365Fixed());
        }

        ext::shared_ptr<EnergyBasisSwap> makeSwap(
            const ext::shared_ptr<CommodityIndex>& payIndex,
            const ext::shared_ptr<CommodityIndex>& receiveIndex,
            const PricingPeriods& pricingPeriods,
            const CommodityUnitCost& basis,
            bool spreadToPayLeg = true,
            const ext::shared_ptr<SecondaryCosts>& secondaryCosts = nullptr) const {
            Handle<YieldTermStructure> zeroCurve = flatCurve(0.0);
            return makeSwapWithCurves(
                payIndex, receiveIndex, pricingPeriods, basis, spreadToPayLeg,
                secondaryCosts, zeroCurve, zeroCurve, zeroCurve);
        }

        ext::shared_ptr<EnergyBasisSwap> makeSwapWithCurves(
            const ext::shared_ptr<CommodityIndex>& payIndex,
            const ext::shared_ptr<CommodityIndex>& receiveIndex,
            const PricingPeriods& pricingPeriods,
            const CommodityUnitCost& basis,
            bool spreadToPayLeg,
            const ext::shared_ptr<SecondaryCosts>& secondaryCosts,
            const Handle<YieldTermStructure>& payCurve,
            const Handle<YieldTermStructure>& receiveCurve,
            const Handle<YieldTermStructure>& discountCurve) const {
            return ext::make_shared<EnergyBasisSwap>(
                calendar_, payIndex, payIndex, receiveIndex, spreadToPayLeg,
                USDCurrency(), USDCurrency(), pricingPeriods, basis, commodityType_,
                secondaryCosts, payCurve, receiveCurve, discountCurve);
        }

        const Date evaluationDate_;
        const Calendar calendar_;
        const CommodityType commodityType_;

      private:
        SavedCommoditySettings savedCommoditySettings_;
    };

}

BOOST_FIXTURE_TEST_SUITE(QuantLibTests, TopLevelFixture)
BOOST_FIXTURE_TEST_SUITE(EnergyBasisSwapTests, EnergyBasisSwapTest::EnergyBasisSwapTestFixture)

BOOST_AUTO_TEST_CASE(testMissingForwardCurve) {
    BOOST_TEST_MESSAGE("Testing a missing commodity index forward curve...");

    auto index = ext::make_shared<CommodityIndex>(
        "index-no-forward", commodityType_, USDCurrency(), BarrelUnitOfMeasure(), calendar_, 1.0,
        ext::shared_ptr<CommodityCurve>(), ext::shared_ptr<ExchangeContracts>(), 0);
    auto missingForwardCurve = [](const Error& e) {
        return std::string(e.what()).find("index [index-no-forward] has no forward curve") !=
               std::string::npos;
    };
    BOOST_CHECK_EXCEPTION(index->forwardPrice(evaluationDate_), Error, missingForwardCurve);

    const Date periodDate(6, January, 2025);
    auto pricingPeriods = periods(periodDate, periodDate, Date(10, January, 2025),
                                  Quantity(commodityType_, BarrelUnitOfMeasure(), 1.0));
    auto zeroCurve = flatCurve(0.0);
    EnergyVanillaSwap swap(true, calendar_, Money(1.0, USDCurrency()), BarrelUnitOfMeasure(),
                           index, USDCurrency(), USDCurrency(), pricingPeriods, commodityType_,
                           nullptr, zeroCurve, zeroCurve, zeroCurve);
    BOOST_CHECK_EXCEPTION(swap.NPV(), Error,
                          ExpectedErrorMessage("does not have any quotes"));

    index->addFixing(evaluationDate_ - 2, 1.0);
    EnergyFuture future(1, Quantity(commodityType_, BarrelUnitOfMeasure(), 1.0),
                        CommodityUnitCost(Money(1.0, USDCurrency()), BarrelUnitOfMeasure()),
                        index, commodityType_, nullptr);
    BOOST_CHECK_EXCEPTION(future.NPV(), Error, missingForwardCurve);
}

BOOST_AUTO_TEST_CASE(testCommodityCurveAndIndexPriceUnits) {
    BOOST_TEST_MESSAGE("Testing commodity curve and index price unit conversions...");
    const Date firstDate(6, January, 2025);
    auto basisCurve = ext::make_shared<CommodityCurve>(
        "unit-basis", commodityType_, USDCurrency(), MBUnitOfMeasure(), calendar_,
        std::vector<Date>{firstDate, firstDate + 1}, std::vector<Real>{1000.0, 1000.0});
    auto curve = ext::make_shared<CommodityCurve>(
        "unit-curve", commodityType_, USDCurrency(), BarrelUnitOfMeasure(), calendar_,
        std::vector<Date>{firstDate, firstDate + 1}, std::vector<Real>{2.0, 2.0});
    curve->setBasisOfCurve(basisCurve);
    CommodityIndex index("unit-index", commodityType_, USDCurrency(), MBUnitOfMeasure(),
                         calendar_, 1.0, curve, ext::shared_ptr<ExchangeContracts>(), 0);

    QL_CHECK_CLOSE(curve->price(firstDate, ext::shared_ptr<ExchangeContracts>(), 0), 3.0, 1e-12);
    QL_CHECK_CLOSE(index.forwardPrice(firstDate), 3000.0, 1e-12);

    auto reverseBasis = ext::make_shared<CommodityCurve>(
        "reverse-unit-basis", commodityType_, USDCurrency(), BarrelUnitOfMeasure(), calendar_,
        std::vector<Date>{firstDate, firstDate + 1}, std::vector<Real>{1.0, 1.0});
    auto reverseCurve = ext::make_shared<CommodityCurve>(
        "reverse-unit-curve", commodityType_, USDCurrency(), MBUnitOfMeasure(), calendar_,
        std::vector<Date>{firstDate, firstDate + 1}, std::vector<Real>{2000.0, 2000.0});
    reverseCurve->setBasisOfCurve(reverseBasis);
    CommodityIndex reverseIndex("reverse-unit-index", commodityType_, USDCurrency(),
                                BarrelUnitOfMeasure(), calendar_, 1.0, reverseCurve,
                                ext::shared_ptr<ExchangeContracts>(), 0);

    QL_CHECK_CLOSE(reverseCurve->price(firstDate, ext::shared_ptr<ExchangeContracts>(), 0),
                   3000.0, 1e-12);
    QL_CHECK_CLOSE(reverseIndex.forwardPrice(firstDate), 3.0, 1e-12);
}

BOOST_AUTO_TEST_CASE(testCurveAndIndexPriceLookupDirection) {
    BOOST_TEST_MESSAGE("Testing curve and index price lookup direction...");

    EnergyBasisSwapTest::InconsistentConversionPaths units;
    const Date firstDate(6, January, 2025);
    auto basisCurve = ext::make_shared<CommodityCurve>(
        "curve-path-basis", commodityType_, USDCurrency(), units.source, calendar_,
        std::vector<Date>{firstDate, firstDate + 1}, std::vector<Real>{6.0, 6.0});
    auto curve = ext::make_shared<CommodityCurve>(
        "curve-path", commodityType_, USDCurrency(), units.target, calendar_,
        std::vector<Date>{firstDate, firstDate + 1}, std::vector<Real>{2.0, 2.0});
    curve->setBasisOfCurve(basisCurve);
    CommodityIndex index("index-path", commodityType_, USDCurrency(), units.target, calendar_, 1.0,
                         basisCurve, ext::shared_ptr<ExchangeContracts>(), 0);

    QL_CHECK_CLOSE(curve->price(firstDate, ext::shared_ptr<ExchangeContracts>(), 0), 3.0, 1e-12);
    QL_CHECK_CLOSE(index.forwardPrice(firstDate), 1.0, 1e-12);
}

BOOST_AUTO_TEST_CASE(testIndependentFutureAndVanillaSwapUnitConversions) {
    BOOST_TEST_MESSAGE("Testing independent future and vanilla swap unit conversions...");

    struct TestCase {
        UnitOfMeasure baseUnit, quantityUnit, indexUnit, tradeUnit;
        Real quantity, indexPrice, tradePrice;
    };
    const std::vector<TestCase> cases = {
        {BarrelUnitOfMeasure(), MBUnitOfMeasure(), BarrelUnitOfMeasure(),
         BarrelUnitOfMeasure(), 2.0, 3.0, 1.0},
        {BarrelUnitOfMeasure(), BarrelUnitOfMeasure(), MBUnitOfMeasure(),
         BarrelUnitOfMeasure(), 2000.0, 3000.0, 1.0},
        {BarrelUnitOfMeasure(), BarrelUnitOfMeasure(), BarrelUnitOfMeasure(),
         MBUnitOfMeasure(), 2000.0, 3.0, 1000.0},
        {MBUnitOfMeasure(), BarrelUnitOfMeasure(), MBUnitOfMeasure(),
         MBUnitOfMeasure(), 2000.0, 3000.0, 1000.0},
        {MBUnitOfMeasure(), MBUnitOfMeasure(), BarrelUnitOfMeasure(),
         MBUnitOfMeasure(), 2.0, 3.0, 1000.0},
        {MBUnitOfMeasure(), MBUnitOfMeasure(), MBUnitOfMeasure(),
         BarrelUnitOfMeasure(), 2.0, 3000.0, 1.0}};

    const Date periodDate(6, January, 2025);
    auto zeroCurve = flatCurve(0.0);
    for (Size i = 0; i < cases.size(); ++i) {
        BOOST_TEST_CONTEXT("case " << i) {
            const auto& test = cases[i];
            CommoditySettings::instance().unitOfMeasure() = test.baseUnit;
            auto index = makeIndex("independent-units-" + std::to_string(i), USDCurrency(),
                                   test.indexUnit, {evaluationDate_, periodDate + 1},
                                   {test.indexPrice, test.indexPrice});
            Quantity quantity(commodityType_, test.quantityUnit, test.quantity);
            EnergyFuture future(1, quantity,
                                CommodityUnitCost(Money(test.tradePrice, USDCurrency()),
                                                  test.tradeUnit),
                                index, commodityType_, nullptr);
            auto pricingPeriods = periods(periodDate, periodDate, Date(10, January, 2025),
                                          quantity);
            EnergyVanillaSwap swap(true, calendar_, Money(test.tradePrice, USDCurrency()),
                                   test.tradeUnit, index, USDCurrency(), USDCurrency(),
                                   pricingPeriods, commodityType_, nullptr, zeroCurve, zeroCurve,
                                   zeroCurve);

            QL_CHECK_CLOSE(future.NPV(), 4000.0, 1e-12);
            QL_CHECK_CLOSE(swap.NPV(), 4000.0, 1e-12);
        }
    }
}

BOOST_AUTO_TEST_CASE(testEnergyFutureQuantityAndPriceUnits) {
    BOOST_TEST_MESSAGE("Testing energy future quantity and price unit conversions...");
    auto index = makeIndex("future-units", USDCurrency(), MBUnitOfMeasure(),
                           {evaluationDate_, evaluationDate_ + 1}, {1000.0, 1000.0});
    auto costs = ext::make_shared<SecondaryCosts>();
    (*costs)["unit fee"] = CommodityUnitCost(Money(100.0, USDCurrency()), MBUnitOfMeasure());
    EnergyFuture future(1, Quantity(commodityType_, MBUnitOfMeasure(), 2.0),
                        CommodityUnitCost(Money(2000.0, USDCurrency()), MBUnitOfMeasure()),
                        index, commodityType_, costs);

    QL_CHECK_CLOSE(future.NPV(), -2200.0, 1e-12);
    QL_CHECK_CLOSE(future.secondaryCostAmounts().at("unit fee").value(), 200.0, 1e-12);
}

BOOST_AUTO_TEST_CASE(testEnergyFutureSecondaryCostWithLotQuantity) {
    BOOST_TEST_MESSAGE("Testing energy future valuation and secondary cost with a lot quantity...");
    auto curve = ext::make_shared<CommodityCurve>(
        "future-lot-curve", commodityType_, USDCurrency(), BarrelUnitOfMeasure(), calendar_,
        std::vector<Date>{evaluationDate_, evaluationDate_ + 1}, std::vector<Real>{2.0, 2.0});
    auto index = ext::make_shared<CommodityIndex>(
        "future-lot-index", commodityType_, USDCurrency(), BarrelUnitOfMeasure(), calendar_, 3.0,
        curve, ext::shared_ptr<ExchangeContracts>(), 0);
    index->addFixing(evaluationDate_, 2.0);
    auto costs = ext::make_shared<SecondaryCosts>();
    (*costs)["unit fee"] = CommodityUnitCost(Money(100.0, USDCurrency()), MBUnitOfMeasure());
    EnergyFuture future(1, Quantity(commodityType_, MBUnitOfMeasure(), 2.0),
                        CommodityUnitCost(Money(1.0, USDCurrency()), BarrelUnitOfMeasure()),
                        index, commodityType_, costs);

    QL_CHECK_CLOSE(future.NPV(), 5400.0, 1e-12);
    QL_CHECK_CLOSE(future.secondaryCostAmounts().at("unit fee").value(), 600.0, 1e-12);
}

BOOST_AUTO_TEST_CASE(testVanillaSwapQuantityAndPriceUnits) {
    BOOST_TEST_MESSAGE("Testing vanilla energy swap quantity and price unit conversions...");
    const Date periodDate(6, January, 2025);
    auto index = makeIndex("vanilla-units", USDCurrency(), MBUnitOfMeasure(),
                           {periodDate, periodDate + 1}, {1000.0, 1000.0});
    auto pricingPeriods = periods(periodDate, periodDate, Date(10, January, 2025),
                                  Quantity(commodityType_, MBUnitOfMeasure(), 2.0));
    auto zeroCurve = flatCurve(0.0);
    EnergyVanillaSwap swap(true, calendar_, Money(2000.0, USDCurrency()), MBUnitOfMeasure(),
                           index, USDCurrency(), USDCurrency(), pricingPeriods, commodityType_,
                           nullptr, zeroCurve, zeroCurve, zeroCurve);

    QL_CHECK_CLOSE(swap.NPV(), -2000.0, 1e-12);
}

BOOST_AUTO_TEST_CASE(testSecondaryUnitCostConversion) {
    BOOST_TEST_MESSAGE("Testing secondary unit cost conversion...");
    const Date periodDate(6, January, 2025);
    auto payIndex = makeIndex("unit-cost-pay", USDCurrency(), BarrelUnitOfMeasure(),
                              {periodDate, periodDate + 1}, {0.0, 0.0});
    auto receiveIndex = makeIndex("unit-cost-receive", USDCurrency(), BarrelUnitOfMeasure(),
                                  {periodDate, periodDate + 1}, {0.0, 0.0});
    auto pricingPeriods = periods(periodDate, periodDate, Date(10, January, 2025),
                                  Quantity(commodityType_, BarrelUnitOfMeasure(), 2000.0));
    auto costs = ext::make_shared<SecondaryCosts>();
    (*costs)["unit fee"] = CommodityUnitCost(Money(100.0, USDCurrency()), MBUnitOfMeasure());
    auto swap = makeSwap(payIndex, receiveIndex, pricingPeriods, noBasis(), true, costs);

    QL_CHECK_CLOSE(swap->NPV(), -200.0, 1e-12);
    QL_CHECK_CLOSE(swap->secondaryCostAmounts().at("unit fee").value(), 200.0, 1e-12);

    CommoditySettings::instance().unitOfMeasure() = MBUnitOfMeasure();
    auto reversePeriods = periods(periodDate, periodDate, Date(10, January, 2025),
                                  Quantity(commodityType_, MBUnitOfMeasure(), 2.0));
    auto reverseCosts = ext::make_shared<SecondaryCosts>();
    (*reverseCosts)["unit fee"] =
        CommodityUnitCost(Money(0.1, USDCurrency()), BarrelUnitOfMeasure());
    auto reverseSwap = makeSwap(payIndex, receiveIndex, reversePeriods,
                                noBasis(MBUnitOfMeasure()), true, reverseCosts);

    QL_CHECK_CLOSE(reverseSwap->NPV(), -200.0, 1e-12);
    QL_CHECK_CLOSE(reverseSwap->secondaryCostAmounts().at("unit fee").value(), 200.0, 1e-12);
}

BOOST_AUTO_TEST_CASE(testSecondaryUnitCostLookupDirection) {
    BOOST_TEST_MESSAGE("Testing secondary unit cost conversion lookup direction...");

    EnergyBasisSwapTest::InconsistentConversionPaths units;
    CommoditySettings::instance().unitOfMeasure() = units.target;
    const Date periodDate(6, January, 2025);
    auto payIndex = makeIndex("cost-path-pay", USDCurrency(), units.target,
                              {periodDate, periodDate + 1}, {0.0, 0.0});
    auto receiveIndex = makeIndex("cost-path-receive", USDCurrency(), units.target,
                                  {periodDate, periodDate + 1}, {0.0, 0.0});
    auto pricingPeriods = periods(periodDate, periodDate, Date(10, January, 2025),
                                  Quantity(commodityType_, units.target, 6.0));
    auto costs = ext::make_shared<SecondaryCosts>();
    (*costs)["unit fee"] = CommodityUnitCost(Money(100.0, USDCurrency()), units.source);
    auto swap = makeSwap(payIndex, receiveIndex, pricingPeriods, noBasis(units.target), true,
                         costs);

    QL_CHECK_CLOSE(swap->NPV(), -100.0, 1e-12);
    QL_CHECK_CLOSE(swap->secondaryCostAmounts().at("unit fee").value(), 100.0, 1e-12);
}

BOOST_AUTO_TEST_CASE(testBasisSwapIndexPricesInSmallerUnit) {
    BOOST_TEST_MESSAGE("Testing basis swap index prices in a smaller unit than the base...");
    CommoditySettings::instance().unitOfMeasure() = MBUnitOfMeasure();
    const Date periodDate(6, January, 2025);
    auto payIndex = makeIndex("small-unit-pay", USDCurrency(), BarrelUnitOfMeasure(),
                              {periodDate, periodDate + 1}, {2.0, 2.0});
    auto receiveIndex = makeIndex("small-unit-receive", USDCurrency(), BarrelUnitOfMeasure(),
                                  {periodDate, periodDate + 1}, {3.0, 3.0});
    auto pricingPeriods = periods(periodDate, periodDate, Date(10, January, 2025),
                                  Quantity(commodityType_, MBUnitOfMeasure(), 2.0));
    auto swap = makeSwap(payIndex, receiveIndex, pricingPeriods, noBasis(MBUnitOfMeasure()));

    QL_CHECK_CLOSE(swap->NPV(), 2000.0, 1e-12);
}

BOOST_AUTO_TEST_CASE(testBasisFxConvertsIntoCommodityCurrency) {
    BOOST_TEST_MESSAGE("Testing basis FX conversion into the commodity currency...");
    const Date periodDate(6, January, 2025);
    auto payIndex = makeIndex("basis-fx-pay", USDCurrency(), BarrelUnitOfMeasure(),
                              {periodDate, periodDate + 1}, {100.0, 100.0});
    auto receiveIndex = makeIndex("basis-fx-receive", USDCurrency(), BarrelUnitOfMeasure(),
                                  {periodDate, periodDate + 1}, {100.0, 100.0});
    auto pricingPeriods = periods(periodDate, periodDate, Date(10, January, 2025),
                                  Quantity(commodityType_, BarrelUnitOfMeasure(), 1.0));

    ExchangeRateManager::instance().add(ExchangeRate(EURCurrency(), USDCurrency(), 2.0),
                                        evaluationDate_, Date(31, December, 2025));
    auto swap = makeSwap(payIndex, receiveIndex, pricingPeriods,
                         CommodityUnitCost(Money(10.0, EURCurrency()), BarrelUnitOfMeasure()));

    BOOST_CHECK_SMALL(swap->NPV() + 20.0, 1.0e-10);
}

BOOST_AUTO_TEST_CASE(testBasisPriceConvertsFromMegabarrelsToBarrels) {
    BOOST_TEST_MESSAGE("Testing basis-price conversion from megabarrels to barrels...");
    const Date periodDate(6, January, 2025);
    auto payIndex = makeIndex("basis-mb-pay", USDCurrency(), BarrelUnitOfMeasure(),
                              {periodDate, periodDate + 1}, {0.0, 0.0});
    auto receiveIndex = makeIndex("basis-mb-receive", USDCurrency(), BarrelUnitOfMeasure(),
                                  {periodDate, periodDate + 1}, {0.0, 0.0});
    auto pricingPeriods = periods(periodDate, periodDate, Date(10, January, 2025),
                                  Quantity(commodityType_, BarrelUnitOfMeasure(), 1.0));
    CommodityUnitCost basis(Money(10.0, USDCurrency()), MBUnitOfMeasure());
    auto swap = makeSwap(payIndex, receiveIndex, pricingPeriods, basis);

    BOOST_CHECK_SMALL(swap->NPV() + 0.01, 1.0e-10);
}

BOOST_AUTO_TEST_CASE(testBasisPriceConvertsFromBarrelsToMegabarrels) {
    BOOST_TEST_MESSAGE("Testing basis-price conversion from barrels to megabarrels...");
    CommoditySettings::instance().unitOfMeasure() = MBUnitOfMeasure();
    const Date periodDate(6, January, 2025);
    auto payIndex = makeIndex("basis-bbl-pay", USDCurrency(), MBUnitOfMeasure(),
                              {periodDate, periodDate + 1}, {0.0, 0.0});
    auto receiveIndex = makeIndex("basis-bbl-receive", USDCurrency(), MBUnitOfMeasure(),
                                  {periodDate, periodDate + 1}, {0.0, 0.0});
    auto pricingPeriods = periods(periodDate, periodDate, Date(10, January, 2025),
                                  Quantity(commodityType_, MBUnitOfMeasure(), 1.0));
    CommodityUnitCost basis(Money(10.0, USDCurrency()), BarrelUnitOfMeasure());
    auto swap = makeSwap(payIndex, receiveIndex, pricingPeriods, basis);

    BOOST_CHECK_SMALL(swap->NPV() + 10000.0, 1.0e-8);
}

BOOST_AUTO_TEST_CASE(testUnsupportedBasisPriceUnitRaisesAnError) {
    BOOST_TEST_MESSAGE("Testing rejection of unsupported basis-price units...");
    const Date periodDate(6, January, 2025);
    auto payIndex = makeIndex("unsupported-basis-pay", USDCurrency(), BarrelUnitOfMeasure(),
                              {periodDate, periodDate + 1}, {0.0, 0.0});
    auto receiveIndex = makeIndex("unsupported-basis-receive", USDCurrency(),
                                  BarrelUnitOfMeasure(),
                                  {periodDate, periodDate + 1}, {0.0, 0.0});
    auto pricingPeriods = periods(periodDate, periodDate, Date(10, January, 2025),
                                  Quantity(commodityType_, BarrelUnitOfMeasure(), 1.0));
    CommodityUnitCost basis(Money(10.0, USDCurrency()), MTUnitOfMeasure());
    auto swap = makeSwap(payIndex, receiveIndex, pricingPeriods, basis);

    BOOST_CHECK_EXCEPTION(swap->NPV(), Error,
                          ExpectedErrorMessage("no conversion available"));
    BOOST_CHECK(!swap->pricingErrors().empty());
    BOOST_CHECK_EQUAL(swap->pricingErrors().back().errorLevel, PricingError::Error);
}

BOOST_AUTO_TEST_CASE(testEmptyPricingPeriodsAreRejected) {
    BOOST_TEST_MESSAGE("Testing rejection of empty pricing periods...");
    const Date periodDate(6, January, 2025);
    auto payIndex = makeIndex("empty-periods-pay", USDCurrency(), BarrelUnitOfMeasure(),
                              {periodDate, periodDate + 1}, {100.0, 100.0});
    auto receiveIndex = makeIndex("empty-periods-receive", USDCurrency(), BarrelUnitOfMeasure(),
                                  {periodDate, periodDate + 1}, {90.0, 90.0});

    BOOST_CHECK_EXCEPTION(makeSwap(payIndex, receiveIndex, {}, noBasis()), Error,
                          ExpectedErrorMessage("no payment dates"));
}

BOOST_AUTO_TEST_CASE(testQuantityIsConvertedFromPeriodUnitToBaseUnit) {
    BOOST_TEST_MESSAGE("Testing quantity conversion from period units to base units...");
    CommoditySettings::instance().unitOfMeasure() = MBUnitOfMeasure();
    const Date periodDate(6, January, 2025);
    auto payIndex = makeIndex("quantity-pay", USDCurrency(), MBUnitOfMeasure(),
                              {periodDate, periodDate + 1}, {0.0, 0.0});
    auto receiveIndex = makeIndex("quantity-receive", USDCurrency(), MBUnitOfMeasure(),
                                  {periodDate, periodDate + 1}, {1.0, 1.0});
    auto pricingPeriods = periods(periodDate, periodDate, Date(10, January, 2025),
                                  Quantity(commodityType_, BarrelUnitOfMeasure(), 1000.0));
    auto swap = makeSwap(payIndex, receiveIndex, pricingPeriods, noBasis(MBUnitOfMeasure()), false);

    BOOST_CHECK_SMALL(swap->NPV() - 1.0, 1.0e-10);
}

BOOST_AUTO_TEST_CASE(testQuantityConversionUsesSourceDirection) {
    BOOST_TEST_MESSAGE("Testing source direction in quantity conversion...");
    const Date periodDate(6, January, 2025);
    auto payIndex = makeIndex("forward-quantity-pay", USDCurrency(), BarrelUnitOfMeasure(),
                              {periodDate, periodDate + 1}, {0.0, 0.0});
    auto receiveIndex = makeIndex("forward-quantity-receive", USDCurrency(), BarrelUnitOfMeasure(),
                                  {periodDate, periodDate + 1}, {1.0, 1.0});
    auto pricingPeriods = periods(periodDate, periodDate, Date(10, January, 2025),
                                  Quantity(commodityType_, MBUnitOfMeasure(), 1.0));
    auto swap = makeSwap(payIndex, receiveIndex, pricingPeriods, noBasis(), false);

    BOOST_CHECK_SMALL(swap->NPV() - 1000.0, 1.0e-10);
}

BOOST_AUTO_TEST_CASE(testPayIndexPriceConvertsFromMegabarrelsToBarrels) {
    BOOST_TEST_MESSAGE("Testing pay-index price conversion from megabarrels to barrels...");
    const Date periodDate(6, January, 2025);
    auto payIndex = makeIndex("pay-price-mb", USDCurrency(), MBUnitOfMeasure(),
                              {periodDate, periodDate + 1}, {1.0, 1.0});
    auto receiveIndex = makeIndex("receive-price-bbl", USDCurrency(), BarrelUnitOfMeasure(),
                                  {periodDate, periodDate + 1}, {0.0, 0.0});
    auto pricingPeriods = periods(periodDate, periodDate, Date(10, January, 2025),
                                  Quantity(commodityType_, BarrelUnitOfMeasure(), 1000.0));
    auto swap = makeSwap(payIndex, receiveIndex, pricingPeriods, noBasis());

    BOOST_CHECK_SMALL(swap->NPV() + 1.0, 1.0e-10);
}

BOOST_AUTO_TEST_CASE(testReceiveIndexPriceConvertsFromMegabarrelsToBarrels) {
    BOOST_TEST_MESSAGE("Testing receive-index price conversion from megabarrels to barrels...");
    const Date periodDate(6, January, 2025);
    auto payIndex = makeIndex("pay-price-bbl", USDCurrency(), BarrelUnitOfMeasure(),
                              {periodDate, periodDate + 1}, {0.0, 0.0});
    auto receiveIndex = makeIndex("receive-price-mb", USDCurrency(), MBUnitOfMeasure(),
                                  {periodDate, periodDate + 1}, {1.0, 1.0});
    auto pricingPeriods = periods(periodDate, periodDate, Date(10, January, 2025),
                                  Quantity(commodityType_, BarrelUnitOfMeasure(), 1000.0));
    auto swap = makeSwap(payIndex, receiveIndex, pricingPeriods, noBasis(), false);

    BOOST_CHECK_SMALL(swap->NPV() - 1.0, 1.0e-10);
}

BOOST_AUTO_TEST_CASE(testUnsupportedQuantityConversionRaisesAnError) {
    BOOST_TEST_MESSAGE("Testing rejection of unsupported quantity conversions...");
    const Date periodDate(6, January, 2025);
    auto payIndex = makeIndex("unsupported-quantity-pay", USDCurrency(), BarrelUnitOfMeasure(),
                              {periodDate, periodDate + 1}, {0.0, 0.0});
    auto receiveIndex = makeIndex("unsupported-quantity-receive", USDCurrency(),
                                  BarrelUnitOfMeasure(), {periodDate, periodDate + 1}, {1.0, 1.0});
    auto pricingPeriods = periods(periodDate, periodDate, Date(10, January, 2025),
                                  Quantity(commodityType_, MTUnitOfMeasure(), 1.0));
    auto swap = makeSwap(payIndex, receiveIndex, pricingPeriods, noBasis(), false);

    BOOST_CHECK_EXCEPTION(swap->NPV(), Error,
                          ExpectedErrorMessage("no conversion available"));
    BOOST_CHECK(!swap->pricingErrors().empty());
    BOOST_CHECK_EQUAL(swap->pricingErrors().back().errorLevel, PricingError::Error);
}

BOOST_AUTO_TEST_CASE(testYieldCurveChangesInvalidateCachedResults) {
    BOOST_TEST_MESSAGE("Testing cache invalidation after yield-curve changes...");
    const Date periodDate(6, January, 2025);
    const Date paymentDate(10, January, 2025);
    auto payIndex = makeIndex("curve-update-pay", USDCurrency(), BarrelUnitOfMeasure(),
                              {periodDate, periodDate + 1}, {100.0, 100.0});
    auto receiveIndex = makeIndex("curve-update-receive", USDCurrency(), BarrelUnitOfMeasure(),
                                  {periodDate, periodDate + 1}, {90.0, 90.0});
    auto pricingPeriods = periods(periodDate, periodDate, paymentDate,
                                  Quantity(commodityType_, BarrelUnitOfMeasure(), 1.0));

    RelinkableHandle<YieldTermStructure> payCurve, receiveCurve, discountCurve;
    payCurve.linkTo(flatCurvePtr(0.0));
    receiveCurve.linkTo(flatCurvePtr(0.0));
    discountCurve.linkTo(flatCurvePtr(0.0));
    auto swap = makeSwapWithCurves(payIndex, receiveIndex, pricingPeriods, noBasis(), true, nullptr,
                                   payCurve, receiveCurve, discountCurve);

    const Real initialNpv = swap->NPV();
    payCurve.linkTo(flatCurvePtr(0.25));
    const Real afterPayCurveRelink = swap->NPV();
    BOOST_CHECK(std::fabs(afterPayCurveRelink - initialNpv) > 1.0e-8);

    receiveCurve.linkTo(flatCurvePtr(0.35));
    const Real afterReceiveCurveRelink = swap->NPV();
    BOOST_CHECK(std::fabs(afterReceiveCurveRelink - afterPayCurveRelink) > 1.0e-8);

    const Real oldDiscountFactor = swap->paymentCashFlows().at(paymentDate)->discountFactor();
    discountCurve.linkTo(flatCurvePtr(0.45));
    swap->NPV();
    const Real newDiscountFactor = swap->paymentCashFlows().at(paymentDate)->discountFactor();
    BOOST_CHECK(std::fabs(newDiscountFactor - oldDiscountFactor) > 1.0e-8);
}

BOOST_AUTO_TEST_CASE(testCommodityCurveChangesInvalidateCachedResults) {
    BOOST_TEST_MESSAGE("Testing swap recalculation after commodity curve changes...");

    const Date pricingDate(6, January, 2025), paymentDate(10, January, 2025);
    auto payIndex = makeIndex("observed-commodity-pay", USDCurrency(), BarrelUnitOfMeasure(),
                              {pricingDate, pricingDate + 1}, {100.0, 100.0});
    auto receiveIndex = makeIndex("observed-commodity-receive", USDCurrency(),
                                  BarrelUnitOfMeasure(), {pricingDate, pricingDate + 1},
                                  {90.0, 90.0});
    auto receiveCurve = receiveIndex->forwardCurve();
    auto pricingPeriods = periods(pricingDate, pricingDate, paymentDate,
                                  Quantity(commodityType_, BarrelUnitOfMeasure(), 1.0));
    auto curve = flatCurve(0.0);
    auto basisSwap = makeSwapWithCurves(payIndex, receiveIndex, pricingPeriods, noBasis(), true,
                                        nullptr, curve, curve, curve);
    EnergyVanillaSwap vanilla(true, calendar_, Money(100.0, USDCurrency()), BarrelUnitOfMeasure(),
                              receiveIndex, USDCurrency(), USDCurrency(), pricingPeriods,
                              commodityType_, nullptr, curve, curve, curve);
    std::vector<EnergySwap*> swaps = {basisSwap.get(), &vanilla};
    auto checkNpv = [&](Real expected) {
        for (EnergySwap* swap : swaps)
            QL_CHECK_SMALL(swap->NPV() - expected, 1.0e-10);
    };
    Flag flag;
    flag.registerWith(receiveIndex);

    checkNpv(-10.0);
    std::map<Date, Real> updatedPrices = {{pricingDate, 95.0}, {pricingDate + 1, 95.0}};
    receiveCurve->setPrices(updatedPrices);
    BOOST_CHECK(flag.isUp());
    checkNpv(-5.0);

    auto firstBasis = ext::make_shared<CommodityCurve>(
        "observed-first-basis", commodityType_, USDCurrency(), BarrelUnitOfMeasure(), calendar_,
        std::vector<Date>{pricingDate, pricingDate + 1}, std::vector<Real>{2.0, 2.0});
    flag.lower();
    receiveCurve->setBasisOfCurve(firstBasis);
    BOOST_CHECK(flag.isUp());
    checkNpv(-3.0);

    auto nestedBasis = ext::make_shared<CommodityCurve>(
        "observed-nested-basis", commodityType_, USDCurrency(), BarrelUnitOfMeasure(), calendar_,
        std::vector<Date>{pricingDate, pricingDate + 1}, std::vector<Real>{1.0, 1.0});
    flag.lower();
    firstBasis->setBasisOfCurve(nestedBasis);
    BOOST_CHECK(flag.isUp());
    checkNpv(-2.0);

    receiveCurve->setBasisOfCurve(firstBasis);
    checkNpv(-2.0);
    flag.lower();
    std::map<Date, Real> updatedBasis = {{pricingDate, 3.0}, {pricingDate + 1, 3.0}};
    nestedBasis->setPrices(updatedBasis);
    BOOST_CHECK(flag.isUp());
    checkNpv(0.0);

    BOOST_CHECK_EXCEPTION(receiveCurve->setBasisOfCurve(receiveCurve), Error,
                          ExpectedErrorMessage("cyclic basis curve chain"));
    BOOST_CHECK_EXCEPTION(nestedBasis->setBasisOfCurve(receiveCurve), Error,
                          ExpectedErrorMessage("cyclic basis curve chain"));
    flag.lower();
    BOOST_CHECK_EXCEPTION(*nestedBasis = *receiveCurve, Error,
                          ExpectedErrorMessage("cyclic basis curve chain"));
    BOOST_CHECK(!flag.isUp());
    checkNpv(0.0);

    auto replacementBasis = ext::make_shared<CommodityCurve>(
        "observed-replacement-basis", commodityType_, USDCurrency(), BarrelUnitOfMeasure(),
        calendar_, std::vector<Date>{pricingDate, pricingDate + 1}, std::vector<Real>{7.0, 7.0});
    flag.lower();
    receiveCurve->setBasisOfCurve(replacementBasis);
    BOOST_CHECK(flag.isUp());
    checkNpv(2.0);

    UnitOfMeasure unsupported("Unsupported observer test unit", "observer-unsupported",
                              UnitOfMeasure::Volume);
    auto invalidBasis = ext::make_shared<CommodityCurve>(
        "observed-invalid-basis", commodityType_, USDCurrency(), unsupported, calendar_,
        std::vector<Date>{pricingDate, pricingDate + 1}, std::vector<Real>{1.0, 1.0});
    flag.lower();
    BOOST_CHECK_THROW(receiveCurve->setBasisOfCurve(invalidBasis), Error);
    BOOST_CHECK(!flag.isUp());
    checkNpv(2.0);

    BOOST_CHECK_EXCEPTION(receiveCurve->setBasisOfCurve(nullptr), Error,
                          ExpectedErrorMessage("null basis curve"));
    std::map<Date, Real> tooFewPrices = {{pricingDate, 1.0}};
    BOOST_CHECK_EXCEPTION(receiveCurve->setPrices(tooFewPrices), Error,
                          ExpectedErrorMessage("too few prices"));
    const CommodityCurve& sameCurve = *receiveCurve;
    *receiveCurve = sameCurve;
    BOOST_CHECK(!flag.isUp());
    checkNpv(2.0);

    flag.lower();
    updatedBasis[pricingDate] = 5.0;
    nestedBasis->setPrices(updatedBasis);
    BOOST_CHECK(!flag.isUp());
    checkNpv(2.0);

    auto copiedCurve = ext::make_shared<CommodityCurve>(*receiveCurve);
    auto assignedCurve = ext::make_shared<CommodityCurve>(*firstBasis);
    *assignedCurve = *receiveCurve;
    Flag copiedFlag, assignedFlag;
    copiedFlag.registerWith(copiedCurve);
    assignedFlag.registerWith(assignedCurve);
    nestedBasis->setPrices(updatedBasis);
    BOOST_CHECK(!assignedFlag.isUp());
    std::map<Date, Real> replacementPrices = {{pricingDate, 8.0}, {pricingDate + 1, 8.0}};
    replacementBasis->setPrices(replacementPrices);
    BOOST_CHECK(flag.isUp());
    BOOST_CHECK(copiedFlag.isUp());
    BOOST_CHECK(assignedFlag.isUp());
    checkNpv(3.0);

    flag.lower();
    *receiveCurve = *replacementBasis;
    BOOST_CHECK(flag.isUp());
    checkNpv(-92.0);
    flag.lower();
    replacementPrices[pricingDate] = 9.0;
    replacementBasis->setPrices(replacementPrices);
    BOOST_CHECK(!flag.isUp());
    checkNpv(-92.0);
}

BOOST_AUTO_TEST_CASE(testAssignedForwardCurveUnitConversion) {
    BOOST_TEST_MESSAGE("Testing index conversion after forward curve assignment...");

    const Date pricingDate(6, January, 2025), paymentDate(10, January, 2025);
    const std::vector<Date> dates{pricingDate, pricingDate + 1};
    auto payIndex = makeIndex("assigned-pay", USDCurrency(), BarrelUnitOfMeasure(),
                              dates, {100.0, 100.0});
    auto receiveIndex = makeIndex("assigned-receive", USDCurrency(), BarrelUnitOfMeasure(),
                                  dates, {90.0, 90.0});
    auto pricingPeriods = periods(pricingDate, pricingDate, paymentDate,
                                  Quantity(commodityType_, BarrelUnitOfMeasure(), 1.0));
    auto swap = makeSwap(payIndex, receiveIndex, pricingPeriods, noBasis());
    QL_CHECK_SMALL(swap->NPV() + 10.0, 1e-10);

    CommodityCurve replacement("assigned-megabarrels", commodityType_, USDCurrency(),
                               MBUnitOfMeasure(), calendar_, dates, {1000.0, 1000.0});
    *receiveIndex->forwardCurve() = replacement;
    QL_CHECK_SMALL(receiveIndex->forwardPrice(pricingDate) - 1.0, 1e-10);
    QL_CHECK_SMALL(swap->NPV() + 99.0, 1e-10);

    CommodityCurve original("assigned-barrels", commodityType_, USDCurrency(),
                            BarrelUnitOfMeasure(), calendar_, dates, {90.0, 90.0});
    *receiveIndex->forwardCurve() = original;
    QL_CHECK_SMALL(receiveIndex->forwardPrice(pricingDate) - 90.0, 1e-10);
    QL_CHECK_SMALL(swap->NPV() + 10.0, 1e-10);

    CommodityCurve missingUnit("assigned-no-unit", commodityType_, USDCurrency(),
                               UnitOfMeasure(), calendar_, dates, {1.0, 1.0});
    *receiveIndex->forwardCurve() = missingUnit;
    BOOST_CHECK_THROW(receiveIndex->forwardPrice(pricingDate), Error);
}

BOOST_AUTO_TEST_CASE(testAssignedBasisCurveUnitConversion) {
    BOOST_TEST_MESSAGE("Testing basis conversion after curve assignment...");

    const Date pricingDate(6, January, 2025);
    const std::vector<Date> dates{pricingDate, pricingDate + 1};
    auto index = makeIndex("assigned-basis-index", USDCurrency(), BarrelUnitOfMeasure(),
                           dates, {100.0, 100.0});
    auto basis = ext::make_shared<CommodityCurve>(
        "assigned-basis", commodityType_, USDCurrency(), BarrelUnitOfMeasure(),
        calendar_, dates, std::vector<Real>{2.0, 2.0});
    auto nested = ext::make_shared<CommodityCurve>(
        "assigned-nested", commodityType_, USDCurrency(), BarrelUnitOfMeasure(),
        calendar_, dates, std::vector<Real>{3.0, 3.0});
    basis->setBasisOfCurve(nested);
    index->forwardCurve()->setBasisOfCurve(basis);
    QL_CHECK_SMALL(index->forwardPrice(pricingDate) - 105.0, 1e-10);

    auto newNested = ext::make_shared<CommodityCurve>(
        "assigned-new-nested", commodityType_, USDCurrency(), MBUnitOfMeasure(),
        calendar_, dates, std::vector<Real>{2000.0, 2000.0});
    CommodityCurve replacement("assigned-new-basis", commodityType_, USDCurrency(),
                               MBUnitOfMeasure(), calendar_, dates, {1000.0, 1000.0});
    replacement.setBasisOfCurve(newNested);
    *basis = replacement;
    QL_CHECK_SMALL(index->forwardPrice(pricingDate) - 103.0, 1e-10);

    CommodityCurve copied(*index->forwardCurve());
    CommodityCurve assigned("assigned-copy", commodityType_, USDCurrency(),
                            BarrelUnitOfMeasure(), calendar_, dates, {0.0, 0.0});
    assigned = *index->forwardCurve();
    QL_CHECK_SMALL(copied.price(pricingDate, {}, 0) - 103.0, 1e-10);
    QL_CHECK_SMALL(assigned.price(pricingDate, {}, 0) - 103.0, 1e-10);

    CommodityCurve newNestedBarrels("assigned-nested-barrels", commodityType_, USDCurrency(),
                                    BarrelUnitOfMeasure(), calendar_, dates, {4.0, 4.0});
    *newNested = newNestedBarrels;
    QL_CHECK_SMALL(index->forwardPrice(pricingDate) - 105.0, 1e-10);
    QL_CHECK_SMALL(copied.price(pricingDate, {}, 0) - 105.0, 1e-10);
    QL_CHECK_SMALL(assigned.price(pricingDate, {}, 0) - 105.0, 1e-10);

    UnitOfMeasure unsupported("Unsupported assigned unit", "assigned-unsupported",
                              UnitOfMeasure::Volume);
    CommodityCurve invalid("assigned-invalid-basis", commodityType_, USDCurrency(), unsupported,
                           calendar_, dates, {1.0, 1.0});
    *basis = invalid;
    BOOST_CHECK_THROW(index->forwardPrice(pricingDate), Error);
    CommodityCurve missingUnit("assigned-no-basis-unit", commodityType_, USDCurrency(),
                               UnitOfMeasure(), calendar_, dates, {1.0, 1.0});
    *basis = missingUnit;
    BOOST_CHECK_THROW(index->forwardPrice(pricingDate), Error);
}

BOOST_AUTO_TEST_CASE(testDuplicatePaymentDatesAreRejected) {
    BOOST_TEST_MESSAGE("Testing rejection of duplicate payment dates...");
    const Date firstDate(6, January, 2025);
    const Date secondDate(7, January, 2025);
    const Date paymentDate(10, January, 2025);
    auto payIndex = makeIndex("duplicate-pay", USDCurrency(), BarrelUnitOfMeasure(),
                              {firstDate, secondDate + 1}, {100.0, 100.0});
    auto receiveIndex = makeIndex("duplicate-receive", USDCurrency(), BarrelUnitOfMeasure(),
                                  {firstDate, secondDate + 1}, {90.0, 90.0});
    PricingPeriods pricingPeriods = {
        ext::make_shared<PricingPeriod>(firstDate, firstDate, paymentDate,
                                        Quantity(commodityType_, BarrelUnitOfMeasure(), 1.0)),
        ext::make_shared<PricingPeriod>(secondDate, secondDate, paymentDate,
                                        Quantity(commodityType_, BarrelUnitOfMeasure(), 1.0))};

    BOOST_CHECK_EXCEPTION(makeSwap(payIndex, receiveIndex, pricingPeriods, noBasis()), Error,
                          ExpectedErrorMessage("duplicate payment date"));
}

BOOST_AUTO_TEST_CASE(testEachIndexUsesItsOwnLastQuoteDate) {
    BOOST_TEST_MESSAGE("Testing that each index uses its own last quote date...");
    const Date firstDate(3, January, 2025);
    const Date secondDate(4, January, 2025);
    const Date paymentDate(10, January, 2025);
    Settings::instance().evaluationDate() = Date(6, January, 2025);
    auto payIndex = makeIndex("fixing-cutoff-pay", USDCurrency(), BarrelUnitOfMeasure(),
                              {firstDate, secondDate}, {1.0, 1.0});
    auto receiveIndex = makeIndex("fixing-cutoff-receive", USDCurrency(), BarrelUnitOfMeasure(),
                                  {firstDate, secondDate}, {10.0, 5.0});
    payIndex->addFixing(firstDate, 10.0);
    payIndex->addFixing(secondDate, 20.0);
    receiveIndex->addFixing(firstDate, 10.0);
    auto pricingPeriods = periods(firstDate, secondDate, paymentDate,
                                  Quantity(commodityType_, BarrelUnitOfMeasure(), 2.0));
    auto swap = makeSwap(payIndex, receiveIndex, pricingPeriods, noBasis());

    BOOST_CHECK_SMALL(swap->NPV() + 15.0, 1.0e-10);
    BOOST_CHECK_EQUAL(swap->pricingErrors().size(), 2U);
    for (const PricingError& error : swap->pricingErrors())
        BOOST_CHECK_EQUAL(error.errorLevel, PricingError::Warning);
}

BOOST_AUTO_TEST_CASE(testBasisCanBeAppliedToReceiveLeg) {
    BOOST_TEST_MESSAGE("Testing application of basis to the receive leg...");
    const Date periodDate(6, January, 2025);
    auto payIndex = makeIndex("receive-basis-pay", USDCurrency(), BarrelUnitOfMeasure(),
                              {periodDate, periodDate + 1}, {100.0, 100.0});
    auto receiveIndex = makeIndex("receive-basis-receive", USDCurrency(), BarrelUnitOfMeasure(),
                                  {periodDate, periodDate + 1}, {100.0, 100.0});
    auto pricingPeriods = periods(periodDate, periodDate, Date(10, January, 2025),
                                  Quantity(commodityType_, BarrelUnitOfMeasure(), 1.0));
    auto swap =
        makeSwap(payIndex, receiveIndex, pricingPeriods,
                 CommodityUnitCost(Money(10.0, USDCurrency()), BarrelUnitOfMeasure()), false);

    BOOST_CHECK_SMALL(swap->NPV() - 10.0, 1.0e-10);
    BOOST_CHECK_EQUAL(swap->dailyPositions().at(periodDate).receiveLegPrice, 110.0);
}

BOOST_AUTO_TEST_CASE(testMultiplePeriodsSecondaryCostsAndDailyPositions) {
    BOOST_TEST_MESSAGE("Testing multiple periods, secondary costs, and daily positions...");
    const Date firstDate(6, January, 2025);
    const Date secondDate(7, January, 2025);
    const Date firstPaymentDate(10, January, 2025);
    const Date secondPaymentDate(11, January, 2025);
    auto payIndex = makeIndex("multiple-periods-pay", USDCurrency(), BarrelUnitOfMeasure(),
                              {firstDate, secondDate + 1}, {100.0, 100.0});
    auto receiveIndex = makeIndex("multiple-periods-receive", USDCurrency(), BarrelUnitOfMeasure(),
                                  {firstDate, secondDate + 1}, {90.0, 90.0});
    PricingPeriods pricingPeriods = {
        ext::make_shared<PricingPeriod>(firstDate, firstDate, firstPaymentDate,
                                        Quantity(commodityType_, BarrelUnitOfMeasure(), 1.0)),
        ext::make_shared<PricingPeriod>(secondDate, secondDate, secondPaymentDate,
                                        Quantity(commodityType_, BarrelUnitOfMeasure(), 1.0))};
    auto secondaryCosts = ext::make_shared<SecondaryCosts>();
    (*secondaryCosts)["fixed fee"] = Money(2.0, USDCurrency());
    auto swap = makeSwap(payIndex, receiveIndex, pricingPeriods, noBasis(), true, secondaryCosts);

    BOOST_CHECK_SMALL(swap->NPV() + 22.0, 1.0e-10);
    BOOST_CHECK_EQUAL(swap->paymentCashFlows().size(), 2U);
    BOOST_CHECK_EQUAL(swap->secondaryCostAmounts().at("fixed fee").value(), 2.0);
    BOOST_CHECK_EQUAL(swap->dailyPositions().size(), 2U);
    BOOST_CHECK(swap->dailyPositions().at(firstDate).unrealized);
    BOOST_CHECK(swap->dailyPositions().at(secondDate).unrealized);
    BOOST_CHECK_SMALL(swap->dailyPositions().at(firstDate).riskDelta + 10.0, 1.0e-10);
}

BOOST_AUTO_TEST_CASE(testZeroQuotesAreReportedAsWarnings) {
    BOOST_TEST_MESSAGE("Testing that zero quotes are reported as warnings...");
    const Date periodDate(6, January, 2025);
    auto payIndex = makeIndex("zero-quote-pay", USDCurrency(), BarrelUnitOfMeasure(),
                              {periodDate, periodDate + 1}, {0.0, 0.0});
    auto receiveIndex = makeIndex("zero-quote-receive", USDCurrency(), BarrelUnitOfMeasure(),
                                  {periodDate, periodDate + 1}, {0.0, 0.0});
    auto pricingPeriods = periods(periodDate, periodDate, Date(10, January, 2025),
                                  Quantity(commodityType_, BarrelUnitOfMeasure(), 1.0));
    auto swap = makeSwap(payIndex, receiveIndex, pricingPeriods, noBasis());

    BOOST_CHECK_SMALL(swap->NPV(), 1.0e-10);
    BOOST_CHECK_GE(swap->pricingErrors().size(), 2U);
    BOOST_CHECK_EQUAL(swap->pricingErrors().front().errorLevel, PricingError::Warning);
}

BOOST_AUTO_TEST_CASE(testMissingCommodityQuotesRaiseAnError) {
    BOOST_TEST_MESSAGE("Testing that missing commodity quotes raise an error...");
    const Date periodDate(6, January, 2025);
    auto emptyCurve =
        ext::make_shared<CommodityCurve>("missing-quotes", commodityType_, USDCurrency(),
                                         BarrelUnitOfMeasure(), calendar_, Actual365Fixed());
    auto payIndex = ext::make_shared<CommodityIndex>(
        "missing-quotes", commodityType_, USDCurrency(), BarrelUnitOfMeasure(), calendar_, 1.0,
        emptyCurve, ext::shared_ptr<ExchangeContracts>(), 0);
    auto receiveIndex = makeIndex("available-quotes", USDCurrency(), BarrelUnitOfMeasure(),
                                  {periodDate, periodDate + 1}, {90.0, 90.0});
    auto pricingPeriods = periods(periodDate, periodDate, Date(10, January, 2025),
                                  Quantity(commodityType_, BarrelUnitOfMeasure(), 1.0));
    auto swap = makeSwap(payIndex, receiveIndex, pricingPeriods, noBasis());

    BOOST_CHECK_EXCEPTION(
        swap->NPV(), Error,
        ExpectedErrorMessage("does not have any quotes or forward prices"));
    BOOST_CHECK(!swap->pricingErrors().empty());
    BOOST_CHECK_EQUAL(swap->pricingErrors().back().errorLevel, PricingError::Error);
}

BOOST_AUTO_TEST_CASE(testEmptyIndexWithoutForwardCurveRaisesAnError) {
    BOOST_TEST_MESSAGE("Testing an empty index without a forward curve...");
    const Date periodDate(6, January, 2025);
    auto payIndex = ext::make_shared<CommodityIndex>(
        "empty-pay-no-forward", commodityType_, USDCurrency(), BarrelUnitOfMeasure(),
        calendar_, 1.0, ext::shared_ptr<CommodityCurve>(),
        ext::shared_ptr<ExchangeContracts>(), 0);
    auto receiveIndex = makeIndex("empty-receive-with-forward", USDCurrency(),
                                  BarrelUnitOfMeasure(),
                                  {periodDate, periodDate + 1}, {90.0, 90.0});
    auto pricingPeriods = periods(periodDate, periodDate, Date(10, January, 2025),
                                  Quantity(commodityType_, BarrelUnitOfMeasure(), 1.0));
    auto swap = makeSwap(payIndex, receiveIndex, pricingPeriods, noBasis());

    BOOST_CHECK_EXCEPTION(swap->NPV(), Error,
                          ExpectedErrorMessage("does not have any quotes or forward prices"));
    BOOST_CHECK(!swap->pricingErrors().empty());
    BOOST_CHECK_EQUAL(swap->pricingErrors().back().errorLevel, PricingError::Error);
}

BOOST_AUTO_TEST_CASE(testForwardOnlyIndexesUseTheirCurves) {
    BOOST_TEST_MESSAGE("Testing forward-only indexes using their curves...");
    const Date periodDate(6, January, 2025);
    auto payCurve = ext::make_shared<CommodityCurve>(
        "forward-only-pay", commodityType_, USDCurrency(), BarrelUnitOfMeasure(),
        calendar_, std::vector<Date>{periodDate, periodDate + 1},
        std::vector<Real>{100.0, 100.0});
    auto receiveCurve = ext::make_shared<CommodityCurve>(
        "forward-only-receive", commodityType_, USDCurrency(), BarrelUnitOfMeasure(),
        calendar_, std::vector<Date>{periodDate, periodDate + 1},
        std::vector<Real>{90.0, 90.0});
    auto payIndex = ext::make_shared<CommodityIndex>(
        "forward-only-pay", commodityType_, USDCurrency(), BarrelUnitOfMeasure(),
        calendar_, 1.0, payCurve, ext::shared_ptr<ExchangeContracts>(), 0);
    auto receiveIndex = ext::make_shared<CommodityIndex>(
        "forward-only-receive", commodityType_, USDCurrency(), BarrelUnitOfMeasure(),
        calendar_, 1.0, receiveCurve, ext::shared_ptr<ExchangeContracts>(), 0);
    auto pricingPeriods = periods(periodDate, periodDate, Date(10, January, 2025),
                                  Quantity(commodityType_, BarrelUnitOfMeasure(), 1.0));
    auto swap = makeSwap(payIndex, receiveIndex, pricingPeriods, noBasis());

    BOOST_CHECK_SMALL(swap->NPV() + 10.0, 1.0e-10);
    BOOST_CHECK_EQUAL(swap->pricingErrors().size(), 2U);
    for (const PricingError& error : swap->pricingErrors())
        BOOST_CHECK_EQUAL(error.errorLevel, PricingError::Warning);
}

BOOST_AUTO_TEST_CASE(testStaleFixingsWithoutForwardCurveRaiseAnError) {
    BOOST_TEST_MESSAGE("Testing stale fixings without a forward curve...");
    const Date periodDate(6, January, 2025);
    auto payIndex = ext::make_shared<CommodityIndex>(
        "stale-pay-no-forward", commodityType_, USDCurrency(), BarrelUnitOfMeasure(),
        calendar_, 1.0, ext::shared_ptr<CommodityCurve>(),
        ext::shared_ptr<ExchangeContracts>(), 0);
    auto receiveIndex = makeIndex("stale-receive", USDCurrency(), BarrelUnitOfMeasure(),
                                  {periodDate, periodDate + 1}, {90.0, 90.0});
    payIndex->addFixing(evaluationDate_, 100.0);
    auto pricingPeriods = periods(periodDate, periodDate, Date(10, January, 2025),
                                  Quantity(commodityType_, BarrelUnitOfMeasure(), 1.0));
    auto swap = makeSwap(payIndex, receiveIndex, pricingPeriods, noBasis());

    BOOST_CHECK_EXCEPTION(swap->NPV(), Error,
                          ExpectedErrorMessage("has no forward price for date"));
    BOOST_CHECK(!swap->pricingErrors().empty());
    BOOST_CHECK_EQUAL(swap->pricingErrors().back().errorLevel, PricingError::Error);
}

BOOST_AUTO_TEST_CASE(testNearPaymentDatesSkipDiscounting) {
    BOOST_TEST_MESSAGE("Testing that near-payment dates skip discounting...");
    const Date periodDate(3, January, 2025);
    const Date paymentDate(3, January, 2025);
    auto payIndex = makeIndex("near-payment-pay", USDCurrency(), BarrelUnitOfMeasure(),
                              {periodDate, periodDate + 1}, {100.0, 100.0});
    auto receiveIndex = makeIndex("near-payment-receive", USDCurrency(), BarrelUnitOfMeasure(),
                                  {periodDate, periodDate + 1}, {90.0, 90.0});
    auto pricingPeriods = periods(periodDate, periodDate, paymentDate,
                                  Quantity(commodityType_, BarrelUnitOfMeasure(), 1.0));
    auto swap = makeSwap(payIndex, receiveIndex, pricingPeriods, noBasis());

    BOOST_CHECK_SMALL(swap->NPV() + 10.0, 1.0e-10);
    BOOST_CHECK_EQUAL(swap->paymentCashFlows().at(paymentDate)->discountFactor(), 1.0);
    BOOST_CHECK(!swap->paymentCashFlows().at(paymentDate)->finalized());
}

BOOST_AUTO_TEST_SUITE_END()
BOOST_AUTO_TEST_SUITE_END()