/* -*- mode: c++; tab-width: 4; indent-tabs-mode: nil; c-basic-offset: 4 -*- */

/*
 Copyright (C) 2010 Manas Bhatt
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
#include <ql/experimental/commodities/commoditypricinghelpers.hpp>
#include <ql/experimental/commodities/commoditytype.hpp>
#include <ql/experimental/commodities/energycommodity.hpp>
#include <ql/experimental/commodities/unitofmeasureconversionmanager.hpp>
#include <ql/experimental/commodities/petroleumunitsofmeasure.hpp>
#include <limits>
#include <vector>

using namespace QuantLib;
using namespace boost::unit_test_framework;

namespace {
    class TestEnergyCommodity : public EnergyCommodity {
      public:
        // Visual C++ 2019 (still supported for a while) fails to upgrade
        // the access from protected to public with the simpler
        //     using EnergyCommodity::calculateUomConversionFactor;
        static Real calculateUomConversionFactor(
                                       const CommodityType& commodityType,
                                       const UnitOfMeasure& fromUnitOfMeasure,
                                       const UnitOfMeasure& toUnitOfMeasure) {
            return EnergyCommodity::calculateUomConversionFactor(
                           commodityType, fromUnitOfMeasure, toUnitOfMeasure);
        }
        static Real calculateUomPriceConversionFactor(
                                       const CommodityType& commodityType,
                                       const UnitOfMeasure& fromUnitOfMeasure,
                                       const UnitOfMeasure& toUnitOfMeasure) {
            return EnergyCommodity::calculateUomPriceConversionFactor(
                           commodityType, fromUnitOfMeasure, toUnitOfMeasure);
        }
    };
}

BOOST_FIXTURE_TEST_SUITE(QuantLibTests, TopLevelFixture)

BOOST_AUTO_TEST_SUITE(CommodityUnitOfMeasureTests)

BOOST_AUTO_TEST_CASE(testCommodityType) {
    BOOST_TEST_MESSAGE("Testing commodity type...");

    CommodityType commodityType("Heating Oil", "HO");

    BOOST_CHECK_EQUAL(commodityType.name(), "Heating Oil");
    BOOST_CHECK_EQUAL(commodityType.code(), "HO");
}

BOOST_AUTO_TEST_CASE(testConversionFactorDirection) {
    BOOST_TEST_MESSAGE("Testing unit-of-measure conversion factor direction...");

    const CommodityType commodityType = NullCommodityType();
    for (const auto& factor : {TestEnergyCommodity::calculateUomConversionFactor,
                               CommodityPricingHelper::calculateUomConversionFactor}) {
        QL_CHECK_CLOSE(factor(commodityType, MBUnitOfMeasure(), BarrelUnitOfMeasure()),
                       1000.0, 1e-12);
        QL_CHECK_CLOSE(factor(commodityType, BarrelUnitOfMeasure(), MBUnitOfMeasure()),
                       0.001, 1e-12);
        QL_CHECK_CLOSE(factor(commodityType, KilolitreUnitOfMeasure(), MBUnitOfMeasure()),
                       1.0 / 158.987294928, 1e-12);
        QL_CHECK_CLOSE(factor(commodityType, MBUnitOfMeasure(), KilolitreUnitOfMeasure()),
                       158.987294928, 1e-12);
        QL_CHECK_CLOSE(factor(commodityType, BarrelUnitOfMeasure(), BarrelUnitOfMeasure()),
                       1.0, 1e-12);
        BOOST_CHECK_EXCEPTION(
            factor(commodityType, BarrelUnitOfMeasure(), MTUnitOfMeasure()), Error,
            ExpectedErrorMessage("no conversion available"));
    }
}

BOOST_AUTO_TEST_CASE(testUnitCostConversion) {
    BOOST_TEST_MESSAGE("Testing commodity unit cost conversion...");

    CommodityUnitCost cost(Money(100.0, USDCurrency()), MBUnitOfMeasure());
    Real converted = CommodityPricingHelper::calculateUnitCost(
        NullCommodityType(), cost, USDCurrency(), BarrelUnitOfMeasure(),
        Settings::instance().evaluationDate());
    QL_CHECK_CLOSE(converted, 0.1, 1e-12);

    CommodityUnitCost reverseCost(Money(0.1, USDCurrency()), BarrelUnitOfMeasure());
    Real reverseConverted = CommodityPricingHelper::calculateUnitCost(
        NullCommodityType(), reverseCost, USDCurrency(), MBUnitOfMeasure(),
        Settings::instance().evaluationDate());
    QL_CHECK_CLOSE(reverseConverted, 100.0, 1e-12);
}

BOOST_AUTO_TEST_CASE(testPriceConversionFactorDirection) {
    BOOST_TEST_MESSAGE("Testing price conversion factor direction...");

    const CommodityType commodityType = NullCommodityType();
    UnitOfMeasure megabarrel("Price factor path megabarrel", "MB", UnitOfMeasure::Volume);
    UnitOfMeasure litre("Price factor path litre", "l", UnitOfMeasure::Volume);
    for (const auto& factor : {TestEnergyCommodity::calculateUomPriceConversionFactor,
                               CommodityPricingHelper::calculateUomPriceConversionFactor}) {
        QL_CHECK_CLOSE(factor(commodityType, MBUnitOfMeasure(), BarrelUnitOfMeasure()),
                       0.001, 1e-12);
        QL_CHECK_CLOSE(factor(commodityType, BarrelUnitOfMeasure(), MBUnitOfMeasure()),
                       1000.0, 1e-12);
        QL_CHECK_CLOSE(factor(commodityType, BarrelUnitOfMeasure(), BarrelUnitOfMeasure()),
                       1.0, 1e-12);
        QL_CHECK_CLOSE(factor(commodityType, megabarrel, litre), 1.0 / 158987.294928, 1e-12);
        BOOST_CHECK_EXCEPTION(
            factor(commodityType, BarrelUnitOfMeasure(), MTUnitOfMeasure()), Error,
            ExpectedErrorMessage("no conversion available"));
    }
}

BOOST_AUTO_TEST_CASE(testUnitCostConversionLookupDirection) {
    BOOST_TEST_MESSAGE("Testing unit cost conversion lookup direction...");

    CommodityType commodityType("Unit cost path test", "unit-cost-path-test");
    UnitOfMeasure first("Unit cost path first", "cost-path-first", UnitOfMeasure::Volume);
    UnitOfMeasure upper("Unit cost path upper", "cost-path-upper", UnitOfMeasure::Volume);
    UnitOfMeasure lower("Unit cost path lower", "cost-path-lower", UnitOfMeasure::Volume);
    UnitOfMeasure last("Unit cost path last", "cost-path-last", UnitOfMeasure::Volume);
    auto& manager = UnitOfMeasureConversionManager::instance();
    manager.add(UnitOfMeasureConversion(commodityType, first, upper, 2.0));
    manager.add(UnitOfMeasureConversion(commodityType, lower, last, 7.0));
    manager.add(UnitOfMeasureConversion(commodityType, upper, last, 3.0));
    manager.add(UnitOfMeasureConversion(commodityType, first, lower, 4.0));

    QL_CHECK_CLOSE(CommodityPricingHelper::calculateUomConversionFactor(
                       commodityType, first, last), 6.0, 1e-12);
    QL_CHECK_CLOSE(CommodityPricingHelper::calculateUomConversionFactor(
                       commodityType, last, first), 1.0 / 28.0, 1e-12);
    QL_CHECK_CLOSE(CommodityPricingHelper::calculateUomPriceConversionFactor(
                       commodityType, first, last), 1.0 / 6.0, 1e-12);
    QL_CHECK_CLOSE(CommodityPricingHelper::calculateUomPriceConversionFactor(
                       commodityType, last, first), 28.0, 1e-12);

    CommodityUnitCost cost(Money(60.0, USDCurrency()), first);
    Real converted = CommodityPricingHelper::calculateUnitCost(
        commodityType, cost, USDCurrency(), last, Settings::instance().evaluationDate());
    QL_CHECK_CLOSE(converted, 10.0, 1e-12);
}

BOOST_AUTO_TEST_CASE(testNonPositiveConversionFactor) {
    BOOST_TEST_MESSAGE("Testing rejection of non-positive unit conversion factors...");

    for (Real factor : {0.0, -1.0}) {
        BOOST_CHECK_EXCEPTION(
            UnitOfMeasureConversion(NullCommodityType(), MBUnitOfMeasure(),
                                    BarrelUnitOfMeasure(), factor),
            Error, ExpectedErrorMessage("unit-of-measure conversion factor must be positive"));
    }

    UnitOfMeasureConversion conversion(NullCommodityType(), MBUnitOfMeasure(),
                                       BarrelUnitOfMeasure(), 1000.0);
    Quantity negative(NullCommodityType(), MBUnitOfMeasure(), -2.0);
    QL_CHECK_CLOSE(conversion.convert(negative).amount(), -2000.0, 1e-12);
}

BOOST_AUTO_TEST_CASE(testUnderflowedChainedConversionFactor) {
    BOOST_TEST_MESSAGE("Testing rejection of underflowed chained unit conversions...");

    Real tiny = std::numeric_limits<Real>::min();
    UnitOfMeasureConversion first(NullCommodityType(), MBUnitOfMeasure(),
                                  BarrelUnitOfMeasure(), tiny);
    UnitOfMeasureConversion second(NullCommodityType(), BarrelUnitOfMeasure(),
                                   GallonUnitOfMeasure(), tiny);
    BOOST_CHECK_EXCEPTION(
        UnitOfMeasureConversion::chain(first, second), Error,
        ExpectedErrorMessage("derived unit-of-measure conversion factor is not positive"));
}

BOOST_AUTO_TEST_CASE(testSmartConversionLookup) {
    BOOST_TEST_MESSAGE("Testing successful multi-hop commodity unit conversion...");

    // These units use known codes without forcing triangulation, exercising smart lookup.
    UnitOfMeasure kilolitre("Smart lookup kilolitre", "kl", UnitOfMeasure::Volume);
    UnitOfMeasure megabarrel("Smart lookup megabarrel", "MB", UnitOfMeasure::Volume);
    const CommodityType commodityType = NullCommodityType();
    QL_CHECK_CLOSE(CommodityPricingHelper::calculateUomConversionFactor(
                       commodityType, kilolitre, megabarrel),
                   1.0 / 158.987294928, 1e-12);
    QL_CHECK_CLOSE(CommodityPricingHelper::calculateUomConversionFactor(
                       commodityType, megabarrel, kilolitre),
                   158.987294928, 1e-12);

    UnitOfMeasure litre("Smart lookup litre", "l", UnitOfMeasure::Volume);
    QL_CHECK_CLOSE(CommodityPricingHelper::calculateUomConversionFactor(
                       commodityType, megabarrel, litre),
                   158987.294928, 1e-12);
    QL_CHECK_CLOSE(CommodityPricingHelper::calculateUomConversionFactor(
                       commodityType, litre, megabarrel),
                   1.0 / 158987.294928, 1e-12);
    QL_CHECK_CLOSE(CommodityPricingHelper::calculateUomPriceConversionFactor(
                       commodityType, megabarrel, litre),
                   1.0 / 158987.294928, 1e-12);
    QL_CHECK_CLOSE(CommodityPricingHelper::calculateUomPriceConversionFactor(
                       commodityType, litre, megabarrel),
                   158987.294928, 1e-12);
    QL_CHECK_CLOSE(CommodityPricingHelper::calculateUomConversionFactor(
                       commodityType, KilolitreUnitOfMeasure(), LitreUnitOfMeasure()),
                   1000.0, 1e-12);
    QL_CHECK_CLOSE(CommodityPricingHelper::calculateUomConversionFactor(
                       commodityType, TokyoKilolitreUnitOfMeasure(), LitreUnitOfMeasure()),
                   1000.0, 1e-12);
}

BOOST_AUTO_TEST_CASE(testMassAndEnergyConversions) {
    BOOST_TEST_MESSAGE("Testing mass and energy unit conversions...");

    struct Conversion {
        UnitOfMeasure source, target;
        Real factor;
    };
    const std::vector<Conversion> conversions = {
        {MTUnitOfMeasure(), KilogramUnitOfMeasure(), 1000.0},
        {GramUnitOfMeasure(), KilogramUnitOfMeasure(), 0.001},
        {PoundUnitOfMeasure(), KilogramUnitOfMeasure(), 0.45359237},
        {ShortTonUnitOfMeasure(), KilogramUnitOfMeasure(), 907.18474},
        {LongTonUnitOfMeasure(), KilogramUnitOfMeasure(), 1016.0469088},
        {TroyOunceUnitOfMeasure(), GramUnitOfMeasure(), 31.1034768},
        {ShortTonUnitOfMeasure(), PoundUnitOfMeasure(), 2000.0},
        {LongTonUnitOfMeasure(), PoundUnitOfMeasure(), 2240.0},
        {KilowattHourUnitOfMeasure(), MegawattHourUnitOfMeasure(), 0.001},
        {MMBtuITUnitOfMeasure(), MegawattHourUnitOfMeasure(), 0.2930710701722222},
        {USThermUnitOfMeasure(), KilowattHourUnitOfMeasure(), 29.30011111111111},
        {USThermUnitOfMeasure(), MMBtuITUnitOfMeasure(), 105480400.0 / 1055055852.62}};

    const CommodityType commodityType = NullCommodityType();
    for (const auto& conversion : conversions) {
        BOOST_TEST_CONTEXT(conversion.source << " to " << conversion.target) {
            auto rate = UnitOfMeasureConversionManager::instance().lookup(
                commodityType, conversion.source, conversion.target);
            Quantity forward = rate.convert(Quantity(commodityType, conversion.source, 1.0));
            Quantity reverse = rate.convert(Quantity(commodityType, conversion.target, 1.0));
            BOOST_CHECK(forward.unitOfMeasure() == conversion.target);
            BOOST_CHECK(reverse.unitOfMeasure() == conversion.source);
            QL_CHECK_CLOSE(forward.amount(), conversion.factor, 1e-10);
            QL_CHECK_CLOSE(reverse.amount(), 1.0 / conversion.factor, 1e-10);
            QL_CHECK_CLOSE(CommodityPricingHelper::calculateUomConversionFactor(
                               commodityType, conversion.source, conversion.target),
                           conversion.factor, 1e-10);
            QL_CHECK_CLOSE(CommodityPricingHelper::calculateUomConversionFactor(
                               commodityType, conversion.target, conversion.source),
                           1.0 / conversion.factor, 1e-10);
            QL_CHECK_CLOSE(CommodityPricingHelper::calculateUomPriceConversionFactor(
                               commodityType, conversion.source, conversion.target),
                           1.0 / conversion.factor, 1e-10);
            QL_CHECK_CLOSE(CommodityPricingHelper::calculateUomPriceConversionFactor(
                               commodityType, conversion.target, conversion.source),
                           conversion.factor, 1e-10);
        }
    }

    BOOST_CHECK_EXCEPTION(
        CommodityPricingHelper::calculateUomConversionFactor(
            commodityType, BarrelUnitOfMeasure(), MTUnitOfMeasure()),
        Error, ExpectedErrorMessage("no conversion available"));
    BOOST_CHECK_EXCEPTION(
        CommodityPricingHelper::calculateUomConversionFactor(
            commodityType, KilogramUnitOfMeasure(), MegawattHourUnitOfMeasure()),
        Error, ExpectedErrorMessage("no conversion available"));
}

BOOST_AUTO_TEST_CASE(testDirect) {

    BOOST_TEST_MESSAGE("Testing direct commodity unit of measure conversions...");

    UnitOfMeasureConversionManager& UOMManager =
        UnitOfMeasureConversionManager::instance();

    //MB to BBL
    Quantity actual =
        UnitOfMeasureConversion(NullCommodityType(), MBUnitOfMeasure(),
                                BarrelUnitOfMeasure(), 1000)
        .convert(Quantity(NullCommodityType(), MBUnitOfMeasure(), 1000));
    Quantity calc =
        UOMManager.lookup(NullCommodityType(), BarrelUnitOfMeasure(),
                          MBUnitOfMeasure(), UnitOfMeasureConversion::Direct)
        .convert(Quantity(NullCommodityType(), MBUnitOfMeasure(), 1000));

     if (!close(calc,actual)) {
        BOOST_FAIL("Wrong result for MB to BBL Conversion: \n"
                   << "    actual:     " << actual << "\n"
                   << "    calculated: " << calc);
    }

     //BBL to Gallon 
     actual =
         UnitOfMeasureConversion(NullCommodityType(), BarrelUnitOfMeasure(),
                                 GallonUnitOfMeasure(), 42)
         .convert(Quantity(NullCommodityType(), GallonUnitOfMeasure(), 1000));
     calc =
         UOMManager.lookup(NullCommodityType(), BarrelUnitOfMeasure(),
                           GallonUnitOfMeasure(),
                           UnitOfMeasureConversion::Direct)
         .convert(Quantity(NullCommodityType(), GallonUnitOfMeasure(), 1000));

     if (!close(calc,actual)) {
        BOOST_FAIL("Wrong result for BBL to Gallon Conversion: \n"
                   << "    actual:     " << actual << "\n"
                   << "    calculated: " << calc);
     }

     //BBL to Litre 
     actual =
         UnitOfMeasureConversion(NullCommodityType(), BarrelUnitOfMeasure(),
                                 LitreUnitOfMeasure(), 158.987294928)
         .convert(Quantity(NullCommodityType(), LitreUnitOfMeasure(), 1000));
     calc =
         UOMManager.lookup(NullCommodityType(),BarrelUnitOfMeasure(),
                           LitreUnitOfMeasure(),
                           UnitOfMeasureConversion::Direct)
         .convert(Quantity(NullCommodityType(), LitreUnitOfMeasure(), 1000));

     if (!close(calc,actual)) {
        BOOST_FAIL("Wrong result for BBL to Litre Conversion: \n"
                   << "    actual:     " << actual << "\n"
                   << "    calculated: " << calc);
     }

     //BBL to KL 
     actual =
         UnitOfMeasureConversion(NullCommodityType(), KilolitreUnitOfMeasure(),
                                 BarrelUnitOfMeasure(), 1000.0 / 158.987294928)
         .convert(Quantity(NullCommodityType(),KilolitreUnitOfMeasure(),1000));
     calc =
         UOMManager.lookup(NullCommodityType(),BarrelUnitOfMeasure(),
                           KilolitreUnitOfMeasure(),
                           UnitOfMeasureConversion::Direct)
         .convert(Quantity(NullCommodityType(),KilolitreUnitOfMeasure(),1000));

     if (!close(calc,actual)) {
        BOOST_FAIL("Wrong result for BBL to KiloLitre Conversion: \n"
                   << "    actual:     " << actual << "\n"
                   << "    calculated: " << calc);
     }

    auto mbGallon = UOMManager.lookup(NullCommodityType(), MBUnitOfMeasure(),
                                      GallonUnitOfMeasure(), UnitOfMeasureConversion::Direct);
    QL_CHECK_CLOSE(mbGallon.convert(Quantity(NullCommodityType(), MBUnitOfMeasure(), 1.0)).amount(),
                   42000.0, 1e-12);
    QL_CHECK_CLOSE(mbGallon.convert(Quantity(NullCommodityType(), GallonUnitOfMeasure(), 42000.0))
                       .amount(),
                   1.0, 1e-12);

    auto gallonLitre = UOMManager.lookup(NullCommodityType(), GallonUnitOfMeasure(),
                                        LitreUnitOfMeasure(), UnitOfMeasureConversion::Direct);
    QL_CHECK_CLOSE(
        gallonLitre.convert(Quantity(NullCommodityType(), GallonUnitOfMeasure(), 1.0)).amount(),
        3.785411784, 1e-12);
    QL_CHECK_CLOSE(
        gallonLitre.convert(Quantity(NullCommodityType(), LitreUnitOfMeasure(), 3.785411784))
            .amount(),
        1.0, 1e-12);
}

BOOST_AUTO_TEST_SUITE_END()

BOOST_AUTO_TEST_SUITE_END()
