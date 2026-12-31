/* -*- mode: c++; tab-width: 4; indent-tabs-mode: nil; c-basic-offset: 4 -*- */

/*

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
#include <ql/pricingengines/bacheliercalculator.hpp>
#include <ql/pricingengines/blackcalculator.hpp>
#include <ql/instruments/payoffs.hpp>
#include <ql/math/comparison.hpp>
#include <ql/math/distributions/normaldistribution.hpp>
#include <ql/math/integrals/gausslobattointegral.hpp>
#include <cmath>
#include <iomanip>
#include <sstream>

using namespace QuantLib;
using namespace boost::unit_test_framework;

BOOST_FIXTURE_TEST_SUITE(QuantLibTests, TopLevelFixture)

BOOST_AUTO_TEST_SUITE(BachelierCalculatorTests)

struct BachelierCalculatorTestData {
    Option::Type type;
    Real strike;
    Real forward;
    Real stdDev;        // Absolute volatility
    Real discount;
    Real tolerance;
    Real refValue;
};

BOOST_AUTO_TEST_CASE(testBachelierCalculatorBasicValues) {
    BOOST_TEST_MESSAGE("Testing BachelierCalculator basic option values...");

    BachelierCalculatorTestData values[] = {
        // type, strike, forward, stdDev (absolute), discount, tolerance
        {Option::Call, 100.0, 100.0, 20.0, 1.0, 1e-8, 7.9788456080286538}, // ATM Call
        {Option::Put, 100.0, 100.0, 20.0, 1.0, 1e-8, 7.9788456080286538},  // ATM Put
        {Option::Call, 90.0, 100.0, 20.0, 1.0, 1e-8, 13.955931148026121},  // ITM Call
        {Option::Put, 110.0, 100.0, 20.0, 1.0, 1e-8, 13.955931148026121},  // ITM Put
        {Option::Call, 110.0, 100.0, 20.0, 1.0, 1e-8, 3.9559311480261217}, // OTM Call
        {Option::Put, 90.0, 100.0, 20.0, 1.0, 1e-8, 3.9559311480261217},   // OTM Put
        { Option::Call, 100.0, 100.0, 0.0,  1.0, 1e-8, 0.0 },  // Zero vol Call
        { Option::Put,  100.0, 100.0, 0.0,  1.0, 1e-8, 0.0 },  // Zero vol Put
        {Option::Call, 0.0, 100.0, 20.0, 1.0, 1e-8, 100.00000106923312},   // Zero strike
    };

    for (auto& data : values) {
        // Test constructor with Option::Type
        BachelierCalculator calc1(data.type, data.strike, data.forward, data.stdDev, data.discount);
        Real value1 = calc1.value();
        
        // Test constructor with Payoff
        ext::shared_ptr<StrikedTypePayoff> payoff(
            new PlainVanillaPayoff(data.type, data.strike));
        BachelierCalculator calc2(payoff, data.forward, data.stdDev, data.discount);
        Real value2 = calc2.value();

        // Both constructors should give the same result
        Real error = std::fabs(value1 - value2);
        if (error > data.tolerance) {
            BOOST_ERROR("BachelierCalculator constructor mismatch for "
                       << (data.type == Option::Call ? "Call" : "Put")
                       << " strike=" << data.strike << " forward=" << data.forward
                       << " stdDev=" << data.stdDev << " discount=" << data.discount
                       << " value1=" << value1 << " value2=" << value2
                       << " error=" << error);
        }

        Real error2 = std::fabs(value1 - data.refValue);
        if (error2 > data.tolerance) {
            BOOST_ERROR("BachelierCalculator constructor rf value error for "
                        << (data.type == Option::Call ? "Call" : "Put") << " strike=" << data.strike
                        << " forward=" << data.forward << " stdDev=" << data.stdDev
                        << " discount=" << data.discount << " value1=" << value1
                        << " value2=" << value2 << " error=" << error);
        }

        // Basic sanity checks
        if (data.stdDev == 0.0) {
            // With zero volatility, option value should be intrinsic value
            Real intrinsic = data.discount * std::max(0.0, 
                data.type == Option::Call ? data.forward - data.strike : data.strike - data.forward);
            if (std::fabs(value1 - intrinsic) > data.tolerance) {
                BOOST_ERROR("BachelierCalculator zero volatility test failed for "
                           << (data.type == Option::Call ? "Call" : "Put")
                           << " expected=" << intrinsic << " calculated=" << value1);
            }
        }

        // Option value should be non-negative
        if (value1 < -data.tolerance) {
            BOOST_ERROR("BachelierCalculator negative option value: " << value1);
        }
    }
}

BOOST_AUTO_TEST_CASE(testBachelierCalculatorGreeks) {
    BOOST_TEST_MESSAGE("Testing BachelierCalculator Greeks calculations...");

    Real forward = 100.0;
    Real strike = 105.0;
    Real stdDev = 20.0;  // Absolute volatility
    Real discount = 0.95;
    Real spot = 98.0;
    Real maturity = 1.0;
    Real tolerance = 1e-6;
    Real refDelta = 0.38900917408288;
    Real refDeltaFwd = 0.38122899060122245;
    Real refGamma = 0.019124047842706517;
    Real refGammaFwd = 0.018366735548135338;
    Real refTheta = -4.1644691862904235;
    Real refVega = 0.36733471096270676;
    Real refRho = 32.682349793874224;
    Real refElasticity = 7.0071783554334042;
    Real refElasticityFwd = 7.0071783554334051;
    Real refItmCashProb = 0.4012936743170763;
    Real refItmAssetProb = 0.47862729767764617;  // N(d) + stdDev*n(d)/F
    Real refDividendRho = -38.122899060122243;
    Real refStrikeSensitivity = -0.38122899060122245;
    Real refStrikeGamma = 0.018366735548135338;
    Real refVanna = 0.0045916838870338345;
    Real refVolga = 0.0011479209717584586;

    BachelierCalculator calc(Option::Call, strike, forward, stdDev, discount);

    Real delta = calc.delta(spot);
    Real deltaForward = calc.deltaForward();
    Real gamma = calc.gamma(spot);
    Real gammaForward = calc.gammaForward();
    Real theta = calc.theta(spot, maturity);
    Real vega = calc.vega(maturity);
    Real rho = calc.rho(maturity);
    Real elasticity = calc.elasticity(spot);
    Real elasticityForward = calc.elasticityForward();
    Real itmCashProb = calc.itmCashProbability();
    Real itmAssetProb = calc.itmAssetProbability();
    Real dividendRho = calc.dividendRho(maturity);
    Real strikeSensitivity = calc.strikeSensitivity();
    Real strikeGamma = calc.strikeGamma();
    Real vanna = calc.vanna(maturity);
    Real volga = calc.volga(maturity);
    
    if (std::fabs(deltaForward - refDeltaFwd) > tolerance) {
        BOOST_ERROR("BachelierCalculator call fwd delta error");
    }

    if (std::fabs(delta - refDelta) > tolerance) {
        BOOST_ERROR("BachelierCalculator call delta error");
    }

    if (std::fabs(gammaForward - refGammaFwd) > tolerance) {
        BOOST_ERROR("BachelierCalculator call fwd gamma error");
    }

    if (std::fabs(gamma - refGamma) > tolerance) {
        BOOST_ERROR("BachelierCalculator call gamma error");
    }

    if (std::fabs(theta - refTheta) > tolerance) {
        BOOST_ERROR("BachelierCalculator call theta error");
    }

    if (std::fabs(vega - refVega) > tolerance) {
        BOOST_ERROR("BachelierCalculator call vega error");
    }

    if (std::fabs(rho - refRho) > tolerance) {
        BOOST_ERROR("BachelierCalculator call rho error");
    }

    if (std::fabs(elasticityForward - refElasticityFwd) > tolerance) {
        BOOST_ERROR("BachelierCalculator call fwd elasticity error");
    }

    if (std::fabs(elasticity - refElasticity) > tolerance) {
        BOOST_ERROR("BachelierCalculator call elasticity error");
    }

    if (std::fabs(itmCashProb - refItmCashProb) > tolerance) {
        BOOST_ERROR("BachelierCalculator call itm cash probability error");
    }

    if (std::fabs(itmAssetProb - refItmAssetProb) > tolerance) {
        BOOST_ERROR("BachelierCalculator call itm asset probability error");
    }

    if (std::fabs(dividendRho - refDividendRho) > tolerance) {
        BOOST_ERROR("BachelierCalculator call dividend rho error");
    }

    if (std::fabs(strikeSensitivity - refStrikeSensitivity) > tolerance) {
        BOOST_ERROR("BachelierCalculator call strike sensitivity error");
    }

    if (std::fabs(strikeGamma - refStrikeGamma) > tolerance) {
        BOOST_ERROR("BachelierCalculator call strike gamma error");
    }

    if (std::fabs(vanna - refVanna) > tolerance) {
        BOOST_ERROR("BachelierCalculator call vanna error");
    }

    if (std::fabs(volga - refVolga) > tolerance) {
        BOOST_ERROR("BachelierCalculator call volga error");
    }

}

BOOST_AUTO_TEST_CASE(testBachelierCalculatorPutCallParity) {
    BOOST_TEST_MESSAGE("Testing BachelierCalculator put-call parity...");

    Real forward = 100.0;
    Real strike = 105.0;
    Real stdDev = 25.0;  // Absolute volatility
    Real discount = 0.95;
    Real tolerance = 1e-10;

    BachelierCalculator callCalc(Option::Call, strike, forward, stdDev, discount);
    BachelierCalculator putCalc(Option::Put, strike, forward, stdDev, discount);

    Real callValue = callCalc.value();
    Real putValue = putCalc.value();

    // Put-Call parity: C - P = discount * (F - K)
    Real paritylhs = callValue - putValue;
    Real parityrhs = discount * (forward - strike);
    Real parityError = std::fabs(paritylhs - parityrhs);

    if (parityError > tolerance) {
        BOOST_ERROR("BachelierCalculator put-call parity violation: "
                   << "C-P=" << paritylhs << " discount*(F-K)=" << parityrhs
                   << " error=" << parityError);
    }
}

BOOST_AUTO_TEST_CASE(testBachelierCalculatorEdgeCases) {
    BOOST_TEST_MESSAGE("Testing BachelierCalculator edge cases...");

    Real tolerance = 1e-8;

    // Test zero volatility
    {
        BachelierCalculator calc(Option::Call, 100.0, 100.0, 0.0, 1.0);
        Real value = calc.value();
        Real refValue = 0.0;
        if (std::fabs(value - refValue) > tolerance) {
            BOOST_ERROR("BachelierCalculator failed for zero volatility: " << value);
        }
    }

    // Test very high volatility
    {
        BachelierCalculator calc(Option::Call, 100.0, 100.0, 200.0, 1.0);
        Real value = calc.value();
        Real refValue = 79.788456080286537;
        if (std::fabs(value - refValue) > tolerance) {
            BOOST_ERROR("BachelierCalculator failed for very high volatility: " << value);
        }
    }

    // Test negative strikes (valid in Bachelier model)
    {
        BachelierCalculator calc(Option::Call, -50.0, 100.0, 20.0, 1.0);
        Real value = calc.value();
        Real intrinsicValue = 100.0 - (-50.0);  // Should be close to intrinsic
        if (value < intrinsicValue - 10.0) {  // Allow some time value
            BOOST_ERROR("BachelierCalculator negative strike call unreasonable: " 
                       << value << " vs intrinsic " << intrinsicValue);
        }
    }

    // Test negative forward (valid in Bachelier model)
    {
        BachelierCalculator calc(Option::Call, 50.0, -100.0, 20.0, 1.0);
        Real value = calc.value();
        Real intrinsicValue = -100.0 - 50.0; // Should be close to intrinsic
        if (value < intrinsicValue + 10.0) {   // Allow some time value
            BOOST_ERROR("BachelierCalculator negative strike call unreasonable: "
                        << value << " vs intrinsic " << intrinsicValue);
        }
    }

    // Test deep ITM call
    {
        BachelierCalculator calc(Option::Call, 50.0, 100.0, 20.0, 1.0);
        Real value = calc.value();
        Real intrinsicValue = 100.0 - 50.0;  // Should be close to intrinsic
        if (value < intrinsicValue - tolerance) {
            BOOST_ERROR("BachelierCalculator deep ITM call below intrinsic: " 
                       << value << " vs " << intrinsicValue);
        }
    }

    // Test deep OTM call
    {
        BachelierCalculator calc(Option::Call, 150.0, 100.0, 20.0, 1.0);
        Real value = calc.value();
        Real refValue = 0.040082743582562863;
        if (std::fabs(value - refValue) > tolerance) {
            BOOST_ERROR("BachelierCalculator deep OTM call negative: " << value);
        }
    }
}

BOOST_AUTO_TEST_CASE(testBachelierCalculatorNumericalDerivatives) {
    BOOST_TEST_MESSAGE("Testing BachelierCalculator numerical derivative consistency...");

    Real forward = 100.0;
    Real strike = 100.0;
    Real stdDev = 20.0;  // Absolute volatility
    Real discount = 0.95;
    Real maturity = 1.0;
    Real bump = 1e-4;
    Real tolerance = 1e-3;

    BachelierCalculator calc(Option::Call, strike, forward, stdDev, discount);

    // Test delta via finite differences
    BachelierCalculator calcUp(Option::Call, strike, forward + bump, stdDev, discount);
    BachelierCalculator calcDown(Option::Call, strike, forward - bump, stdDev, discount);
    
    Real analyticalDelta = calc.deltaForward();
    Real numericalDelta = (calcUp.value() - calcDown.value()) / (2.0 * bump);
    Real deltaError = std::fabs(analyticalDelta - numericalDelta);

    if (deltaError > tolerance) {
        BOOST_ERROR("BachelierCalculator delta finite difference test failed: "
                   << "analytical=" << analyticalDelta 
                   << " numerical=" << numericalDelta 
                   << " error=" << deltaError);
    }

    // Test gamma via finite differences
    Real analyticalGamma = calc.gammaForward();
    Real numericalGamma = (calcUp.deltaForward() - calcDown.deltaForward()) / (2.0 * bump);
    Real gammaError = std::fabs(analyticalGamma - numericalGamma);

    if (gammaError > tolerance) {
        BOOST_ERROR("BachelierCalculator gamma finite difference test failed: "
                   << "analytical=" << analyticalGamma 
                   << " numerical=" << numericalGamma 
                   << " error=" << gammaError);
    }

    // Test vega via finite differences
    BachelierCalculator calcVolUp(Option::Call, strike, forward, stdDev + bump, discount);
    BachelierCalculator calcVolDown(Option::Call, strike, forward, stdDev - bump, discount);
    
    Real analyticalVega = calc.vega(maturity);
    Real numericalVega = (calcVolUp.value() - calcVolDown.value()) / (2.0 * bump);
    Real vegaError = std::fabs(analyticalVega - numericalVega * std::sqrt(maturity));

    if (vegaError > tolerance) {
        BOOST_ERROR("BachelierCalculator vega finite difference test failed: "
                   << "analytical=" << analyticalVega 
                   << " numerical=" << numericalVega * std::sqrt(maturity)
                   << " error=" << vegaError);
    }

    // --- Vanna and Volga tests ---
    // Analytical values
    Real vanna = calc.vanna(maturity);
    Real volga = calc.volga(maturity);

    // Finite difference for vanna: dVega/dForward
    BachelierCalculator calcFwdUp(Option::Call, strike, forward + bump, stdDev, discount);
    BachelierCalculator calcFwdDown(Option::Call, strike, forward - bump, stdDev, discount);
    Real vegaFwdUp = calcFwdUp.vega(maturity);
    Real vegaFwdDown = calcFwdDown.vega(maturity);
    Real vannaFD = (vegaFwdUp - vegaFwdDown) / (2.0 * bump);

    if (std::fabs(vanna - vannaFD) > tolerance) {
        BOOST_ERROR("BachelierCalculator call vanna error: analytical="
                    << vanna << " finite-diff=" << vannaFD << " error=" << (vanna - vannaFD));
    }

    // Finite difference for volga: dVega/dVol
    Real vegaVolUp = calcVolUp.vega(maturity);
    Real vegaVolDown = calcVolDown.vega(maturity);
    Real volgaFD = (vegaVolUp - vegaVolDown) / (2.0 * bump);

    if (std::fabs(volga - volgaFD) > tolerance) {
        BOOST_ERROR("BachelierCalculator call volga error: analytical="
                    << volga << " finite-diff=" << volgaFD << " error=" << (volga - volgaFD));
    }
}

BOOST_AUTO_TEST_CASE(testBachelierCalculatorThetaAndVannaWithCarry) {
    BOOST_TEST_MESSAGE("Testing BachelierCalculator theta and vanna with non-zero carry...");

    Real spot = 98.0, strike = 105.0, r = 0.04, q = 0.01, sigma = 20.0, maturity = 1.5;
    Real h = 1e-4;
    Real tolerance = 1e-6;

    for (auto type : {Option::Call, Option::Put}) {
        auto calculatorAt = [&](Time t) {
            return BachelierCalculator(type, strike, spot * std::exp((r - q) * t),
                                       sigma * std::sqrt(t), std::exp(-r * t));
        };
        BachelierCalculator calc = calculatorAt(maturity);

        // theta is the change in value as the maturity shortens, with the
        // forward, the discount and the standard deviation all following it
        Real theta = calc.theta(spot, maturity);
        Real thetaFD = -(calculatorAt(maturity + h).value() - calculatorAt(maturity - h).value())
                       / (2.0 * h);
        if (std::fabs(theta - thetaFD) > tolerance) {
            BOOST_ERROR("BachelierCalculator " << type << " theta error:"
                        << "\n    analytical:  " << theta
                        << "\n    finite diff: " << thetaFD);
        }

        // vanna is the change in vega as the forward moves
        Real forward = spot * std::exp((r - q) * maturity);
        Real stdDev = sigma * std::sqrt(maturity);
        Real discount = std::exp(-r * maturity);
        BachelierCalculator up(type, strike, forward + h, stdDev, discount);
        BachelierCalculator down(type, strike, forward - h, stdDev, discount);
        Real vanna = calc.vanna(maturity);
        Real vannaFD = (up.vega(maturity) - down.vega(maturity)) / (2.0 * h);
        if (std::fabs(vanna - vannaFD) > tolerance) {
            BOOST_ERROR("BachelierCalculator " << type << " vanna error:"
                        << "\n    analytical:  " << vanna
                        << "\n    finite diff: " << vannaFD);
        }
    }
}

BOOST_AUTO_TEST_CASE(testBachelierCalculatorAgainstAnalyticalFormula) {
    BOOST_TEST_MESSAGE("Testing BachelierCalculator against analytical Bachelier formula...");

    Real forward = 100.0;
    Real strike = 95.0;
    Real stdDev = 15.0;  // Absolute volatility
    Real discount = 0.98;
    Real tolerance = 1e-10;

    BachelierCalculator calc(Option::Call, strike, forward, stdDev, discount);
    Real calculatedValue = calc.value();

    // Analytical Bachelier formula: C = (F-K)*N(d) + ?*n(d)
    // where d = (F-K)/?
    Real d = (forward - strike) / stdDev;
    CumulativeNormalDistribution N;
    NormalDistribution n;
    
    Real analyticalValue = discount * ((forward - strike) * N(d) + stdDev * n(d));
    Real error = std::fabs(calculatedValue - analyticalValue);

    if (error > tolerance) {
        BOOST_ERROR("BachelierCalculator analytical formula test failed: "
                   << "calculated=" << calculatedValue 
                   << " analytical=" << analyticalValue
                   << " error=" << error);
    }
}

BOOST_AUTO_TEST_CASE(testBachelierCalculatorZeroVolatilityGreeks) {
    BOOST_TEST_MESSAGE("Testing BachelierCalculator Greeks with zero volatility...");

    Real tolerance = 1e-10;
    Real forward = 100.0;
    Real discount = 1.0;
    Real spot = 98.0;
    Real maturity = 1.0;
    Real stdDev = 0.0;  // Zero absolute volatility

    // Test different moneyness scenarios
    struct ZeroVolTestCase {
        Option::Type type;
        Real strike;
        std::string description;
        Real expectedDelta;
        Real expectedGamma;
        Real expectedVega;
        Real expectedTheta;
    };

    ZeroVolTestCase testCases[] = {
        // ITM options should have delta = 1 for calls, -1 for puts (approximately)
        {Option::Call, 90.0, "ITM Call", 1.0, 0.0, 0.0, 0.0},
        {Option::Put, 110.0, "ITM Put", -1.0, 0.0, 0.0, 0.0},
        // ATM options in Bachelier model
        {Option::Call, 100.0, "ATM Call", 0.5, 0.0, 0.0, 0.0},
        {Option::Put, 100.0, "ATM Put", -0.5, 0.0, 0.0, 0.0},
        // OTM options should have delta = 0
        {Option::Call, 90.0, "OTM Call", 0.0, 0.0, 0.0, 0.0},
        {Option::Put, 110.0, "OTM Put", 0.0, 0.0, 0.0, 0.0},
        // Test negative strikes (valid in Bachelier model)
        {Option::Call, -10.0, "Negative Strike Call", 1.0, 0.0, 0.0, 0.0},
        {Option::Put, 200.0, "High Strike Put", -1.0, 0.0, 0.0, 0.0}
    };

    for (const auto& testCase : testCases) {
        BachelierCalculator calc(testCase.type, testCase.strike, forward, stdDev, discount);

        Real deltaForward = calc.deltaForward();
        Real delta = calc.delta(spot);
        Real gammaForward = calc.gammaForward();
        Real gamma = calc.gamma(spot);
        Real vega = calc.vega(maturity);
        Real theta = calc.theta(spot, maturity);
        Real rho = calc.rho(maturity);
        Real dividendRho = calc.dividendRho(maturity);

        // All Greeks should be finite (not NaN or infinite)
        if (!std::isfinite(deltaForward) || !std::isfinite(delta) || 
            !std::isfinite(gammaForward) || !std::isfinite(gamma) ||
            !std::isfinite(vega) || !std::isfinite(theta) || 
            !std::isfinite(rho) || !std::isfinite(dividendRho)) {
            BOOST_ERROR("BachelierCalculator " << testCase.description 
                       << " produced non-finite Greeks with zero volatility");
        }

        // Gamma should be zero (no convexity with zero vol)
        if (std::fabs(gammaForward) > tolerance || std::fabs(gamma) > tolerance) {
            BOOST_ERROR("BachelierCalculator " << testCase.description 
                       << " gamma should be zero with zero volatility: "
                       << "gammaForward=" << gammaForward << " gamma=" << gamma);
        }

        // Vega should be zero (no vol sensitivity)  
        if (std::fabs(vega) > tolerance) {
            BOOST_ERROR("BachelierCalculator " << testCase.description 
                       << " vega should be zero with zero volatility: " << vega);
        }

        // For clearly ITM/OTM cases, check delta bounds
        if (testCase.strike < forward - 5.0) { // Clearly ITM call
            if (testCase.type == Option::Call && (deltaForward < 0.99 || deltaForward > 1.01)) {
                BOOST_ERROR("BachelierCalculator ITM call deltaForward should be ~1.0 with zero vol: " 
                           << deltaForward);
            }
        }
        if (testCase.strike > forward + 5.0) { // Clearly OTM call
            if (testCase.type == Option::Call && std::fabs(deltaForward) > tolerance) {
                BOOST_ERROR("BachelierCalculator OTM call deltaForward should be ~0.0 with zero vol: " 
                           << deltaForward);
            }
        }

        // Strike sensitivities should be finite
        Real strikeSens = calc.strikeSensitivity();
        Real strikeGamma = calc.strikeGamma();
        
        if (!std::isfinite(strikeSens) || !std::isfinite(strikeGamma)) {
            BOOST_ERROR("BachelierCalculator " << testCase.description 
                       << " strike sensitivities should be finite with zero volatility");
        }

        // Test ITM probabilities
        Real itmCashProb = calc.itmCashProbability();
        Real itmAssetProb = calc.itmAssetProbability();
        
        if (!std::isfinite(itmCashProb) || !std::isfinite(itmAssetProb)) {
            BOOST_ERROR("BachelierCalculator " << testCase.description 
                       << " ITM probabilities should be finite with zero volatility");
        }

        // In Bachelier model with zero vol, ITM probabilities should be 0 or 1
        Real expectedProb = (testCase.type == Option::Call) ? 
                           (forward > testCase.strike ? 1.0 : (forward == testCase.strike ? 0.5 : 0.0)) :
                           (forward < testCase.strike ? 1.0 : (forward == testCase.strike ? 0.5 : 0.0));
        
        if (std::fabs(itmCashProb - expectedProb) > tolerance) {
            BOOST_ERROR("BachelierCalculator " << testCase.description 
                       << " ITM cash probability incorrect with zero vol: expected=" 
                       << expectedProb << " actual=" << itmCashProb);
        }

        Real vanna = calc.vanna(maturity);
        Real volga = calc.volga(maturity);

        if (std::fabs(vanna) > tolerance) {
            BOOST_ERROR("BachelierCalculator "
                        << testCase.description
                        << " vanna should be zero with zero volatility: " << vanna);
        }
        if (std::fabs(volga) > tolerance) {
            BOOST_ERROR("BachelierCalculator "
                        << testCase.description
                        << " volga should be zero with zero volatility: " << volga);
        }
    }
}

BOOST_AUTO_TEST_CASE(testBachelierVsBlackConvergence) {
    BOOST_TEST_MESSAGE("Testing BachelierCalculator convergence to BlackCalculator for small relative volatilities...");

    Real forward = 100.0;
    Real strike = 100.0;
    Real relativeVol = 0.01;  // 1% relative volatility
    Real absoluteVol = relativeVol * forward;  // Convert to absolute
    Real discount = 1.0;
    Real tolerance = 1e-2;  // Looser tolerance for convergence test

    BachelierCalculator bachelierCalc(Option::Call, strike, forward, absoluteVol, discount);
    BlackCalculator blackCalc(Option::Call, strike, forward, relativeVol, discount);

    Real bachelierValue = bachelierCalc.value();
    Real blackValue = blackCalc.value();

    // For small relative volatilities, Bachelier should approximate Black-Scholes
    Real error = std::fabs(bachelierValue - blackValue);
    Real relativeError = error / blackValue;

    if (relativeError > tolerance) {
        BOOST_ERROR("BachelierCalculator vs BlackCalculator convergence test failed: "
                   << "bachelier=" << bachelierValue 
                   << " black=" << blackValue
                   << " relative error=" << relativeError);
    }
}

enum class BachelierTestPayoff { PlainVanilla, CashOrNothing, AssetOrNothing, Gap };

const BachelierTestPayoff bachelierTestPayoffs[] = {
    BachelierTestPayoff::PlainVanilla, BachelierTestPayoff::CashOrNothing,
    BachelierTestPayoff::AssetOrNothing, BachelierTestPayoff::Gap};

std::string payoffName(BachelierTestPayoff kind) {
    switch (kind) {
      case BachelierTestPayoff::PlainVanilla:
        return "plain vanilla";
      case BachelierTestPayoff::CashOrNothing:
        return "cash-or-nothing";
      case BachelierTestPayoff::AssetOrNothing:
        return "asset-or-nothing";
      case BachelierTestPayoff::Gap:
        return "gap";
      default:
        QL_FAIL("unknown payoff");
    }
}

ext::shared_ptr<StrikedTypePayoff> makeTestPayoff(BachelierTestPayoff kind,
                                                  Option::Type type,
                                                  Real strike,
                                                  Real secondStrike) {
    switch (kind) {
      case BachelierTestPayoff::PlainVanilla:
        return ext::make_shared<PlainVanillaPayoff>(type, strike);
      case BachelierTestPayoff::CashOrNothing:
        return ext::make_shared<CashOrNothingPayoff>(type, strike, 10.0);
      case BachelierTestPayoff::AssetOrNothing:
        return ext::make_shared<AssetOrNothingPayoff>(type, strike);
      case BachelierTestPayoff::Gap:
        return ext::make_shared<GapPayoff>(type, strike, secondStrike);
      default:
        QL_FAIL("unknown payoff");
    }
}

// discounted expectation of the payoff when the forward at expiry is
// normally distributed, split at the strike where the payoff can jump
Real integrateBachelierPayoff(const StrikedTypePayoff& payoff,
                              Real forward, Real stdDev, Real discount) {
    NormalDistribution density(forward, stdDev);
    auto integrand = [&](Real x) { return payoff(x) * density(x); };
    GaussLobattoIntegral integrator(100000, 1e-13);
    Real lower = forward - 12.0 * stdDev, upper = forward + 12.0 * stdDev;
    Real strike = std::min(std::max(payoff.strike(), lower), upper);
    return discount * (integrator(integrand, lower, strike) + integrator(integrand, strike, upper));
}

void checkBachelierResult(const std::string& description,
                          const std::string& quantity,
                          Real calculated,
                          Real expected,
                          Real tolerance) {
    if (std::fabs(calculated - expected) > tolerance * std::max(1.0, std::fabs(expected)))
        BOOST_ERROR("BachelierCalculator " << quantity << " error for " << description << ":"
                    << std::setprecision(12)
                    << "\n    calculated: " << calculated
                    << "\n    expected:   " << expected);
}

BOOST_AUTO_TEST_CASE(testBachelierCalculatorNonVanillaPayoffs) {
    BOOST_TEST_MESSAGE("Testing BachelierCalculator values and Greeks for non-vanilla payoffs...");

    struct MarketData {
        Real forward, strike, stdDev, discount;
    };
    MarketData data[] = {
        {100.0, 105.0, 20.0, 0.95},
        {100.0, 90.0, 12.0, 0.90},
        {-0.5, 0.25, 0.8, 0.97},  // negative forward
        {2.0, 2.0, 0.5, 1.0},     // at the money
    };
    // maturity different from 1 so that sqrt(T) factors don't cancel
    Time maturity = 2.5;
    CumulativeNormalDistribution N;

    for (const auto& market : data) {
        for (auto kind : bachelierTestPayoffs) {
            for (auto type : {Option::Call, Option::Put}) {
                Real forward = market.forward, strike = market.strike,
                     stdDev = market.stdDev, discount = market.discount;
                Real secondStrike = strike + 0.4 * stdDev;
                auto calculatorAt = [&](Real f, Real s, Real k) {
                    return BachelierCalculator(makeTestPayoff(kind, type, k, secondStrike), f, s,
                                               discount);
                };
                std::ostringstream description;
                description << payoffName(kind) << " " << type << " with forward " << forward
                            << ", strike " << strike << ", stdDev " << stdDev;

                BachelierCalculator calc = calculatorAt(forward, stdDev, strike);

                Real expectedValue = integrateBachelierPayoff(
                    *makeTestPayoff(kind, type, strike, secondStrike), forward, stdDev, discount);
                checkBachelierResult(description.str(), "value", calc.value(), expectedValue,
                                     1e-9);

                Real phi = (type == Option::Call) ? 1.0 : -1.0;
                checkBachelierResult(description.str(), "ITM cash probability",
                                     calc.itmCashProbability(),
                                     N(phi * (forward - strike) / stdDev), 1e-12);

                Real h = 1e-4 * stdDev;
                Real tolerance = 1e-6;

                BachelierCalculator forwardUp = calculatorAt(forward + h, stdDev, strike);
                BachelierCalculator forwardDown = calculatorAt(forward - h, stdDev, strike);
                checkBachelierResult(description.str(), "forward delta", calc.deltaForward(),
                                     (forwardUp.value() - forwardDown.value()) / (2.0 * h),
                                     tolerance);
                checkBachelierResult(description.str(), "forward gamma", calc.gammaForward(),
                                     (forwardUp.deltaForward() - forwardDown.deltaForward()) /
                                         (2.0 * h),
                                     tolerance);
                checkBachelierResult(description.str(), "vanna", calc.vanna(maturity),
                                     (forwardUp.vega(maturity) - forwardDown.vega(maturity)) /
                                         (2.0 * h),
                                     tolerance);

                // vega and volga are taken with respect to the volatility
                // sigma = stdDev/sqrt(T), hence d/dsigma = sqrt(T) d/dstdDev
                BachelierCalculator stdDevUp = calculatorAt(forward, stdDev + h, strike);
                BachelierCalculator stdDevDown = calculatorAt(forward, stdDev - h, strike);
                checkBachelierResult(description.str(), "vega", calc.vega(maturity),
                                     std::sqrt(maturity) * (stdDevUp.value() - stdDevDown.value()) /
                                         (2.0 * h),
                                     tolerance);
                checkBachelierResult(description.str(), "volga", calc.volga(maturity),
                                     std::sqrt(maturity) *
                                         (stdDevUp.vega(maturity) - stdDevDown.vega(maturity)) /
                                         (2.0 * h),
                                     tolerance);

                BachelierCalculator strikeUp = calculatorAt(forward, stdDev, strike + h);
                BachelierCalculator strikeDown = calculatorAt(forward, stdDev, strike - h);
                checkBachelierResult(description.str(), "strike sensitivity",
                                     calc.strikeSensitivity(),
                                     (strikeUp.value() - strikeDown.value()) / (2.0 * h),
                                     tolerance);
                checkBachelierResult(
                    description.str(), "strike gamma", calc.strikeGamma(),
                    (strikeUp.strikeSensitivity() - strikeDown.strikeSensitivity()) / (2.0 * h),
                    tolerance);
            }
        }
    }
}

BOOST_AUTO_TEST_CASE(testBachelierCalculatorNonVanillaCarryGreeks) {
    BOOST_TEST_MESSAGE(
        "Testing BachelierCalculator theta, rho and dividend rho for non-vanilla payoffs...");

    Real spot = 98.0, strike = 105.0, secondStrike = 110.0;
    Rate r = 0.04, q = 0.01;
    Volatility sigma = 20.0;
    Time maturity = 1.5;
    Real tolerance = 1e-6;

    for (auto kind : bachelierTestPayoffs) {
        for (auto type : {Option::Call, Option::Put}) {
            auto payoff = makeTestPayoff(kind, type, strike, secondStrike);
            auto calculatorAt = [&](Time t, Rate rate, Rate dividend) {
                return BachelierCalculator(payoff, spot * std::exp((rate - dividend) * t),
                                           sigma * std::sqrt(t), std::exp(-rate * t));
            };
            std::ostringstream description;
            description << payoffName(kind) << " " << type;

            BachelierCalculator calc = calculatorAt(maturity, r, q);

            Time dt = 1e-4;
            checkBachelierResult(description.str(), "theta", calc.theta(spot, maturity),
                                 -(calculatorAt(maturity + dt, r, q).value() -
                                   calculatorAt(maturity - dt, r, q).value()) /
                                     (2.0 * dt),
                                 tolerance);

            Rate dr = 1e-5;
            checkBachelierResult(description.str(), "rho", calc.rho(maturity),
                                 (calculatorAt(maturity, r + dr, q).value() -
                                  calculatorAt(maturity, r - dr, q).value()) /
                                     (2.0 * dr),
                                 tolerance);
            checkBachelierResult(description.str(), "dividend rho", calc.dividendRho(maturity),
                                 (calculatorAt(maturity, r, q + dr).value() -
                                  calculatorAt(maturity, r, q - dr).value()) /
                                     (2.0 * dr),
                                 tolerance);
        }
    }
}

BOOST_AUTO_TEST_CASE(testBachelierCalculatorOutOfTheMoneyPuts) {
    BOOST_TEST_MESSAGE("Testing BachelierCalculator with far out-of-the-money puts...");

    // With these inputs N(d) is 1 to machine precision (or exactly 1 at zero
    // volatility), so a put has the same alpha as a worthless call.
    Real forward = 100.0, strike = 90.0, secondStrike = 95.0, discount = 0.95;
    Real tolerance = 1e-12;

    for (Real stdDev : {0.0, 0.5, 1.0}) {
        for (auto kind : bachelierTestPayoffs) {
            BachelierCalculator calc(makeTestPayoff(kind, Option::Put, strike, secondStrike),
                                     forward, stdDev, discount);
            std::ostringstream description;
            description << payoffName(kind) << " put with stdDev " << stdDev;

            checkBachelierResult(description.str(), "value", calc.value(), 0.0, tolerance);
            checkBachelierResult(description.str(), "forward delta", calc.deltaForward(), 0.0,
                                 tolerance);
            checkBachelierResult(description.str(), "strike sensitivity",
                                 calc.strikeSensitivity(), 0.0, tolerance);
            checkBachelierResult(description.str(), "ITM cash probability",
                                 calc.itmCashProbability(), 0.0, tolerance);
        }
    }
}


BOOST_AUTO_TEST_CASE(testBachelierCalculatorItmAssetProbability) {
    BOOST_TEST_MESSAGE("Testing BachelierCalculator ITM probability in the asset measure...");

    // With the forward as numeraire, the probability of exercise is the
    // value of the asset-or-nothing payoff divided by the discounted forward.
    struct MarketData {
        Real forward, strike, stdDev;
    };
    MarketData data[] = {
        {100.0, 105.0, 20.0}, {100.0, 90.0, 12.0}, {0.03, 0.02, 0.01}, {2.0, 2.0, 0.5}};
    Real discount = 0.95;
    Real tolerance = 1e-12;

    for (const auto& market : data) {
        Real probabilities = 0.0;
        for (auto type : {Option::Call, Option::Put}) {
            BachelierCalculator calc(type, market.strike, market.forward, market.stdDev,
                                     discount);
            BachelierCalculator assetOrNothing(
                ext::make_shared<AssetOrNothingPayoff>(type, market.strike), market.forward,
                market.stdDev, discount);
            std::ostringstream description;
            description << type << " with forward " << market.forward << ", strike "
                        << market.strike << ", stdDev " << market.stdDev;

            checkBachelierResult(description.str(), "ITM asset probability",
                                 calc.itmAssetProbability(),
                                 assetOrNothing.value() / (discount * market.forward), tolerance);
            probabilities += calc.itmAssetProbability();
        }
        checkBachelierResult("forward " + std::to_string(market.forward),
                             "call plus put ITM asset probability", probabilities, 1.0, tolerance);
    }

    // the asset measure is not defined without a positive forward
    BachelierCalculator negativeForward(Option::Call, 0.25, -0.5, 0.8, discount);
    BOOST_CHECK_THROW(negativeForward.itmAssetProbability(), Error);
}


BOOST_AUTO_TEST_SUITE_END()

BOOST_AUTO_TEST_SUITE_END()