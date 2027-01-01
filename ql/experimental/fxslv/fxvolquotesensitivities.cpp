/* -*- mode: c++; tab-width: 4; indent-tabs-mode: nil; c-basic-offset: 4 -*- */

/*
 Copyright (C) 2026 Raghav Subbarao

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

#include <ql/exercise.hpp>
#include <ql/experimental/fxslv/fxvolquotesensitivities.hpp>
#include <ql/pricingengines/blackformula.hpp>
#include <ql/time/daycounters/actual365fixed.hpp>
#include <ql/utilities/dataformatters.hpp>
#include <cmath>
#include <sstream>
#include <utility>

namespace QuantLib {

    namespace {

        // Reference tenor of the rega and sega shifts: 1 month
        const Real T_1M = 1.0 / 12.0;

        void requireSameShape(const std::vector<Real>& a,
                              const std::vector<Real>& b,
                              const std::string& what) {
            QL_REQUIRE(a.size() == b.size(),
                       "the shift has " << a.size() << " " << what << ", the quotes " << b.size());
        }

        FxVolQuoteShift smileShift(const FxPairMarket& market, bool riskReversals) {
            FxVolQuoteShift s = fxZeroVolQuoteShift(market, riskReversals ? "risk reversals" : "butterflies");
            const Actual365Fixed dc;
            for (Size i = 0; i < market.pillars().size(); ++i) {
                const Time t = dc.yearFraction(market.asOf(), market.pillars()[i]);
                for (auto& v : riskReversals ? s.direction.riskReversals[i] : s.direction.butterflies[i])
                    v = std::sqrt(T_1M / t);
            }
            return s;
        }

    }

    FxVolQuotes FxVolQuoteShift::applied(const FxVolQuotes& quotes, Real size) const {
        requireSameShape(direction.atms, quotes.atms, "ATMs");
        QL_REQUIRE(direction.riskReversals.size() == quotes.riskReversals.size() &&
                   direction.butterflies.size() == quotes.butterflies.size(),
                   "the shift " << name << " has a different number of tenors than the quotes");
        FxVolQuotes q = quotes;
        for (Size i = 0; i < q.atms.size(); ++i) {
            q.atms[i] += size * direction.atms[i];
            requireSameShape(direction.riskReversals[i], q.riskReversals[i], "risk reversals");
            requireSameShape(direction.butterflies[i], q.butterflies[i], "butterflies");
            for (Size j = 0; j < q.riskReversals[i].size(); ++j)
                q.riskReversals[i][j] += size * direction.riskReversals[i][j];
            for (Size j = 0; j < q.butterflies[i].size(); ++j)
                q.butterflies[i][j] += size * direction.butterflies[i][j];
        }
        return q;
    }

    FxVolQuoteShift fxZeroVolQuoteShift(const FxPairMarket& market, std::string name) {
        FxVolQuoteShift s{std::move(name), market.quotes()};
        for (auto& v : s.direction.atms)
            v = 0.0;
        for (auto& rr : s.direction.riskReversals)
            for (auto& v : rr)
                v = 0.0;
        for (auto& bf : s.direction.butterflies)
            for (auto& v : bf)
                v = 0.0;
        return s;
    }

    FxVolQuoteShift fxParallelAtmShift(const FxPairMarket& market) {
        FxVolQuoteShift s = fxZeroVolQuoteShift(market, "parallel ATM");
        for (auto& v : s.direction.atms)
            v = 1.0;
        return s;
    }

    FxVolQuoteShift fxWeightedAtmShift(const FxPairMarket& market) {
        FxVolQuoteShift s = fxZeroVolQuoteShift(market, "parallel ATM");
        const Actual365Fixed dc;
        for (Size i = 0; i < market.pillars().size(); ++i)
            const Time t = dc.yearFraction(market.asOf(), market.pillars()[i]);
            s.direction.atms[i] = std::sqrt(T_1M / t);
        return s;
    }

    FxVolQuoteShift fxRiskReversalShift(const FxPairMarket& market) {
        return smileShift(market, true);
    }

    FxVolQuoteShift fxButterflyShift(const FxPairMarket& market) {
        return smileShift(market, false);
    }

    std::vector<FxVolQuoteShift> fxBucketedShifts(const FxPairMarket& market) {
        const FxVolQuotes& q = market.quotes();
        std::vector<FxVolQuoteShift> result;
        auto deltaName = [&](Size j) {
            std::ostringstream out;
            out << std::lround(100.0 * q.deltas[j]);
            return out.str();
        };
        for (Size i = 0; i < q.atms.size(); ++i) {
            std::ostringstream tenor;
            tenor << io::short_period(q.tenors[i]);
            FxVolQuoteShift atm = fxZeroVolQuoteShift(market, tenor.str() + " ATM");
            atm.direction.atms[i] = 1.0;
            result.push_back(std::move(atm));
            for (Size j = 0; j < q.riskReversals[i].size(); ++j) {
                FxVolQuoteShift rr =
                    fxZeroVolQuoteShift(market, tenor.str() + " " + deltaName(j) + "RR");
                rr.direction.riskReversals[i][j] = 1.0;
                result.push_back(std::move(rr));
            }
            for (Size j = 0; j < q.butterflies[i].size(); ++j) {
                FxVolQuoteShift bf =
                    fxZeroVolQuoteShift(market, tenor.str() + " " + deltaName(j) + "BF");
                bf.direction.butterflies[i][j] = 1.0;
                result.push_back(std::move(bf));
            }
        }
        return result;
    }

    FxVolQuoteSensitivities::FxVolQuoteSensitivities(FxPairMarket market,
                                                     std::vector<FxVolQuoteShift> shifts,
                                                     std::vector<Real> steps)
    : market_(std::move(market)), shifts_(std::move(shifts)), steps_(std::move(steps)),
      shifted_(shifts_.size()) {
        QL_REQUIRE(steps_.size() == 1 || steps_.size() == shifts_.size(),
                   "one step, or one per shift, needed: " << steps_.size() << " steps given for "
                                                          << shifts_.size() << " shifts");
        if (steps_.size() == 1)
            steps_.resize(shifts_.size(), steps_.front());
        for (Real s : steps_)
            QL_REQUIRE(s > 0.0, "the steps must be positive");
        // fail now, not when a shifted market is first needed
        for (const auto& s : shifts_)
            (void)s.applied(market_.quotes(), 0.0);
    }

    const FxVolQuoteShift& FxVolQuoteSensitivities::shift(Size i) const {
        QL_REQUIRE(i < shifts_.size(), "no shift " << i);
        return shifts_[i];
    }

    Real FxVolQuoteSensitivities::step(Size i) const {
        QL_REQUIRE(i < steps_.size(), "no shift " << i);
        return steps_[i];
    }

    const FxPairMarket& FxVolQuoteSensitivities::shifted(Size i, bool up) const {
        QL_REQUIRE(i < shifts_.size(), "no shift " << i);
        if (shifted_[i].empty()) {
            const FxVolQuotes& q = market_.quotes();
            shifted_[i].push_back(market_.withQuotes(shifts_[i].applied(q, -steps_[i])));
            shifted_[i].push_back(market_.withQuotes(shifts_[i].applied(q, +steps_[i])));
        }
        return shifted_[i][up ? 1 : 0];
    }

    Real
    FxVolQuoteSensitivities::totalVol(const FxPairMarket& market, const Date& expiry, Real strike) {
        return std::sqrt(market.volSurface()->blackVariance(expiry, strike, true));
    }

    Real
    FxVolQuoteSensitivities::totalVolSensitivity(Size i, const Date& expiry, Real strike) const {
        return (totalVol(shifted(i, true), expiry, strike) -
                totalVol(shifted(i, false), expiry, strike)) /
               (2.0 * step(i));
    }

    Real FxVolQuoteSensitivities::totalVolConvexity(Size i, const Date& expiry, Real strike) const {
        const Real h = step(i);
        return (totalVol(shifted(i, true), expiry, strike) -
                2.0 * totalVol(market_, expiry, strike) +
                totalVol(shifted(i, false), expiry, strike)) /
               (h * h);
    }

    std::vector<Real> FxVolQuoteSensitivities::totalVolSensitivities(const Date& expiry,
                                                                     Real strike) const {
        std::vector<Real> result(size());
        for (Size i = 0; i < size(); ++i)
            result[i] = totalVolSensitivity(i, expiry, strike);
        return result;
    }

    std::vector<Real> FxVolQuoteSensitivities::vanillaVegas(const VanillaOption& option,
                                                            Real notional) const {
        QL_REQUIRE(option.exercise()->type() == Exercise::European,
                   "vanilla vegas need a European option");
        const auto payoff = ext::dynamic_pointer_cast<StrikedTypePayoff>(option.payoff());
        QL_REQUIRE(payoff, "non-striked payoff given");
        const Date expiry = option.exercise()->lastDate();
        const Real K = payoff->strike();
        // Black on the smile, as AnalyticEuropeanEngine prices it on the
        // market's process
        const auto black = market_.blackProcess();
        const DiscountFactor Bd = black->riskFreeRate()->discount(expiry);
        const Real F = market_.spot() * black->dividendYield()->discount(expiry) / Bd;
        const Real vega =
            blackFormulaStdDevDerivative(K, F, totalVol(market_, expiry, K), Bd) * notional * 0.01;
        std::vector<Real> result = totalVolSensitivities(expiry, K);
        for (Real& v : result)
            v *= vega;
        return result;
    }

}
