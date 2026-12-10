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
#include <ql/experimental/fxslv/fxfdvanillaengine.hpp>
#include <ql/experimental/fxslv/fxgreekmodel.hpp>
#include <ql/pricingengines/vanilla/analyticeuropeanengine.hpp>
#include <ql/quotes/simplequote.hpp>
#include <ql/termstructures/volatility/equityfx/blackconstantvol.hpp>
#include <ql/time/calendars/nullcalendar.hpp>
#include <algorithm>
#include <cmath>
#include <functional>
#include <ostream>
#include <sstream>

namespace QuantLib {

    namespace {

        // the change of a model's delta with a parallel shift of the ATM quotes
        Real vannaFromDeltas(const FxVanillaRepricer& pricer,
                             Real volBump,
                             const std::function<Real(const FxPairMarket&)>& delta) {
            const FxPairMarket& m = pricer.market();
            return (delta(FxVanillaRepricer::withAtmsShifted(m, +volBump)) -
                    delta(FxVanillaRepricer::withAtmsShifted(m, -volBump))) /
                   (2.0 * volBump);
        }

        void requireEuropean(const FxVanillaRepricer& pricer, const FxGreekModel& model) {
            QL_REQUIRE(!pricer.earlyExercise(),
                       model.name() << " greeks need a European option: with early "
                                       "exercise there is no single implied vol to move");
        }

    }

    // FxVanillaRepricer

    FxVanillaRepricer::FxVanillaRepricer(ext::shared_ptr<VanillaOption> option,
                                         FxPairMarket market,
                                         Real notional,
                                         Size tGrid,
                                         Size xGrid,
                                         Volatility localVolFallback)
    : option_(std::move(option)), market_(std::move(market)), notional_(notional), tGrid_(tGrid),
      xGrid_(xGrid), localVolFallback_(localVolFallback) {
        QL_REQUIRE(option_ != nullptr, "null option");
        const auto payoff = ext::dynamic_pointer_cast<StrikedTypePayoff>(option_->payoff());
        QL_REQUIRE(payoff, "non-striked payoff given");
        strike_ = payoff->strike();
    }

    Date FxVanillaRepricer::expiry() const {
        return option_->exercise()->lastDate();
    }

    bool FxVanillaRepricer::earlyExercise() const {
        return option_->exercise()->type() != Exercise::European;
    }

    const ext::shared_ptr<FdmMesher>& FxVanillaRepricer::mesher() const {
        if (!mesher_)
            mesher_ = makeMesher(market_.blackProcess());
        return mesher_;
    }

    ext::shared_ptr<FdmMesher> FxVanillaRepricer::makeMesher(
        const ext::shared_ptr<GeneralizedBlackScholesProcess>& process) const {
        return FxFdBlackScholesVanillaEngine::makeMesher(process, process->time(expiry()), strike_,
                                                         xGrid_);
    }

    FxVanillaRepricer::Valuation
    FxVanillaRepricer::valuation(const ext::shared_ptr<GeneralizedBlackScholesProcess>& process,
                                 const ext::shared_ptr<FdmMesher>& mesher) const {
        return valuation(*option_, process, mesher);
    }

    FxVanillaRepricer::Valuation
    FxVanillaRepricer::valuation(VanillaOption& option,
                                 const ext::shared_ptr<GeneralizedBlackScholesProcess>& process,
                                 const ext::shared_ptr<FdmMesher>& mesher) const {
        if (mesher)
            option.setPricingEngine(
                ext::make_shared<FxFdBlackScholesVanillaEngine>(process, mesher, tGrid_, true));
        else
            option.setPricingEngine(ext::make_shared<AnalyticEuropeanEngine>(process));
        return {option.NPV() * notional_, option.delta() * notional_, option.gamma() * notional_};
    }

    FxVanillaRepricer::Valuation
    FxVanillaRepricer::blackValuation(const FxPairMarket& market, Volatility vol, Real spot) const {
        const auto black = market.blackProcess();
        return valuation(ext::make_shared<GeneralizedBlackScholesProcess>(
            Handle<Quote>(ext::make_shared<SimpleQuote>(spot)), black->dividendYield(),
            black->riskFreeRate(),
            Handle<BlackVolTermStructure>(ext::make_shared<BlackConstantVol>(
                market.asOf(), NullCalendar(), vol, market.tradingTimeDayCounter()))));
    }

    Real FxVanillaRepricer::value(const FxPairMarket& market) const {
        if (earlyExercise())
            return valuation(market.localVolProcess(localVolFallback_), mesher()).value;
        return valuation(market.blackProcess()).value;
    }

    Real FxVanillaRepricer::value() const {
        if (value_ == Null<Real>())
            value_ = value(market_);
        return value_;
    }

    FxPairMarket FxVanillaRepricer::withAtmsShifted(const FxPairMarket& market, Real shift) {
        FxVolQuotes q = market.quotes();
        for (auto& atm : q.atms)
            atm += shift;
        return market.withQuotes(q);
    }

    // FxGreekModel

    std::ostream& operator<<(std::ostream& out, FxGreekModel::Type type) {
        switch (type) {
            case FxGreekModel::StickyStrike:
                return out << "sticky strike";
            case FxGreekModel::StickyDelta:
                return out << "sticky delta";
            case FxGreekModel::FrozenLocalVol:
                return out << "frozen local vol";
            case FxGreekModel::Bartlett:
                return out << "Bartlett";
            default:
                QL_FAIL("unknown FX greek model");
        }
    }

    std::ostream& operator<<(std::ostream& out, const FxGreekModel& model) {
        return out << model.name();
    }

    ext::shared_ptr<FxGreekModel> makeFxGreekModel(FxGreekModel::Type type) {
        switch (type) {
            case FxGreekModel::StickyStrike:
                return ext::make_shared<FxStickyStrikeGreekModel>();
            case FxGreekModel::StickyDelta:
                return ext::make_shared<FxStickyDeltaGreekModel>();
            case FxGreekModel::FrozenLocalVol:
                return ext::make_shared<FxFrozenLocalVolGreekModel>();
            case FxGreekModel::Bartlett:
                return ext::make_shared<FxSurfaceDynamicsGreekModel>(
                    ext::make_shared<FxModelImpliedDynamics>());
            default:
                QL_FAIL("unknown FX greek model");
        }
    }

    // sticky strike

    FxSpotGreeks FxStickyStrikeGreekModel::spotGreeks(const FxVanillaRepricer& pricer,
                                                      Real,
                                                      Real volBump) const {
        requireEuropean(pricer, *this);
        // Black at the option's implied vol, read from a market's surface
        // and held as spot moves
        auto atTheVolOf = [&](const FxPairMarket& m) {
            const Volatility vol = m.volSurface()->blackVol(pricer.expiry(), pricer.strike(), true);
            return pricer.blackValuation(m, vol, m.spot());
        };
        const auto base = atTheVolOf(pricer.market());
        const Real vanna = vannaFromDeltas(
            pricer, volBump, [&](const FxPairMarket& m) { return atTheVolOf(m).delta; });
        return {base.delta, base.gamma, vanna};
    }

    // sticky delta

    FxSpotGreeks FxStickyDeltaGreekModel::spotGreeks(const FxVanillaRepricer& pricer,
                                                     Real spotBump,
                                                     Real volBump) const {
        // markets rebuilt from the same quotes at the bumped spots: the smile
        // re-anchors in delta there
        const FxPairMarket& market = pricer.market();
        const Real ds = market.spot() * spotBump;
        auto delta = [&](const FxPairMarket& m) {
            return (pricer.value(m.withSpot(m.spot() + ds)) -
                    pricer.value(m.withSpot(m.spot() - ds))) /
                   (2.0 * ds);
        };
        const Real up = pricer.value(market.withSpot(market.spot() + ds));
        const Real down = pricer.value(market.withSpot(market.spot() - ds));
        return {(up - down) / (2.0 * ds), (up - 2.0 * pricer.value() + down) / (ds * ds),
                vannaFromDeltas(pricer, volBump, delta)};
    }

    // frozen local vol

    FxFrozenLocalVolGreekModel::FxFrozenLocalVolGreekModel(Size timePoints,
                                                           Size strikePoints,
                                                           Real strikeSpread)
    : timePoints_(timePoints), strikePoints_(strikePoints), strikeSpread_(strikeSpread) {
        QL_REQUIRE(timePoints_ >= 2, "at least 2 time points needed");
        QL_REQUIRE(strikePoints_ >= 2, "at least 2 strike points needed");
        QL_REQUIRE(strikeSpread_ > 0.0, "the strike spread must be positive");
    }

    std::pair<std::vector<Time>, std::vector<Real>>
    FxFrozenLocalVolGreekModel::grid(const FxVanillaRepricer& pricer) const {
        const FxPairMarket& market = pricer.market();
        const auto black = market.blackProcess();
        const Time T = black->time(pricer.expiry());
        QL_REQUIRE(T > 0.0, "option has expired; cannot build local vol grid");

        const std::vector<Volatility>& atms = market.quotes().atms;
        Real avgAtm = 0.0;
        for (Volatility v : atms)
            avgAtm += v;
        avgAtm /= static_cast<Real>(atms.size());

        // local vol steps at the pillars (forward variance is flat between
        // them), and the frozen surface interpolates linearly between its
        // times: a point either side of each pillar keeps each step a step
        // rather than smearing it across a whole interval of the grid.  The
        // last point is just before the expiry: Dupire differentiates
        // forward in time, so at an expiry on a pillar it would give the
        // local vol of the interval after it.  The offset exceeds the
        // forward step of FxLocalVolSurface's time derivative (1e-4), which
        // would otherwise still reach across the pillar.
        const Time eps = 2.0e-4;
        std::vector<Time> times(timePoints_);
        for (Size i = 0; i < timePoints_; ++i)
            times[i] = T * (i + 1.0) / static_cast<Real>(timePoints_);
        times.back() = T - eps;
        for (const Date& pillar : market.pillars()) {
            const Time tp = black->time(pillar);
            if (tp > 2.0 * eps && tp < T - 2.0 * eps) {
                times.push_back(tp - eps);
                times.push_back(tp + eps);
            }
        }
        std::sort(times.begin(), times.end());

        const Real S = market.spot();
        const Real halfWidth = strikeSpread_ * avgAtm * std::sqrt(T);
        std::vector<Real> strikes(strikePoints_);
        for (Size j = 0; j < strikePoints_; ++j) {
            const Real u = 2.0 * j / static_cast<Real>(strikePoints_ - 1) - 1.0;
            strikes[j] = S * std::exp(halfWidth * u);
        }
        return {times, strikes};
    }

    ext::shared_ptr<FixedLocalVolSurface>
    FxFrozenLocalVolGreekModel::frozenLocalVol(const FxPairMarket& market,
                                               const std::vector<Time>& times,
                                               const std::vector<Real>& strikes,
                                               Volatility localVolFallback) {
        const auto lv = market.localVolProcess(localVolFallback)->localVolatility();
        auto lvMatrix = ext::make_shared<Matrix>(strikes.size(), times.size());
        for (Size ti = 0; ti < times.size(); ++ti)
            for (Size si = 0; si < strikes.size(); ++si)
                (*lvMatrix)[si][ti] = lv->localVol(times[ti], strikes[si], true);
        auto result = ext::make_shared<FixedLocalVolSurface>(
            market.asOf(), times, strikes, lvMatrix, market.tradingTimeDayCounter());
        result->enableExtrapolation();
        return result;
    }

    FxSpotGreeks FxFrozenLocalVolGreekModel::spotGreeks(const FxVanillaRepricer& pricer,
                                                        Real,
                                                        Real volBump) const {
        // local vols frozen in (t, K) at today's spot, for the base and the
        // vol-shifted surfaces, on the same grid; delta and gamma read from
        // the solution on today's finite-difference grid at today's spot,
        // rather than a spot bump within a cell of it
        const auto lvGrid = grid(pricer);
        const std::vector<Time>& times = lvGrid.first;
        const std::vector<Real>& strikes = lvGrid.second;
        const auto black = pricer.market().blackProcess();
        auto frozen = [&](const FxPairMarket& m) {
            return pricer.valuation(ext::make_shared<GeneralizedBlackScholesProcess>(
                                        black->stateVariable(), black->dividendYield(),
                                        black->riskFreeRate(), black->blackVolatility(),
                                        Handle<LocalVolTermStructure>(frozenLocalVol(
                                            m, times, strikes, pricer.localVolFallback()))),
                                    pricer.mesher());
        };
        const auto base = frozen(pricer.market());
        const Real vanna = vannaFromDeltas(pricer, volBump,
                                           [&](const FxPairMarket& m) { return frozen(m).delta; });
        return {base.delta, base.gamma, vanna};
    }

    // smile dynamics

    FxSurfaceDynamicsGreekModel::FxSurfaceDynamicsGreekModel(
        ext::shared_ptr<FxSurfaceDynamics> dynamics)
    : dynamics_(std::move(dynamics)) {
        QL_REQUIRE(dynamics_ != nullptr, "null smile dynamics");
        std::ostringstream name;
        if (ext::dynamic_pointer_cast<FxModelImpliedDynamics>(dynamics_))
            name << "Bartlett";
        else if (ext::dynamic_pointer_cast<FxStickyStrikeDynamics>(dynamics_))
            name << "sticky-strike dynamics";
        else if (auto d = ext::dynamic_pointer_cast<FxStickyDeltaDynamics>(dynamics_))
            name << "sticky-delta dynamics" << (d->convexity() ? " with convexity" : "");
        else if (auto d = ext::dynamic_pointer_cast<FxSkewStickinessDynamics>(dynamics_))
            name << "skew stickiness " << d->ratio();
        else
            name << "smile dynamics";
        name_ = name.str();
    }

    FxSpotGreeks FxSurfaceDynamicsGreekModel::spotGreeks(const FxVanillaRepricer& pricer,
                                                       Real spotBump,
                                                       Real volBump) const {
        requireEuropean(pricer, *this);
        const Date expiry = pricer.expiry();
        const Real K = pricer.strike();
        // value, delta and gamma in a market, the total vol at the strike
        // moved by the dynamics on the market's own smile at the expiry
        auto valuation = [&](const FxPairMarket& m) {
            const auto section = m.smileSection(expiry, m.expiryQuotes(expiry));
            const Real alpha = dynamics_->volForwardSensitivity(*section, K);
            const Real kappa = dynamics_->volForwardConvexity(*section, K);
            // total vol, the same on any time axis
            const Real stdDev = std::sqrt(m.volSurface()->blackVariance(expiry, K, true));
            const Time T = m.blackProcess()->time(expiry);
            const Real S = m.spot();
            auto value = [&](Real x) {
                const Real moved = stdDev + alpha * x + kappa * x * x;
                QL_REQUIRE(moved > 0.0, name_ << ": the vol at " << K
                                              << " moves below zero at a spot of " << S * (1 + x));
                return pricer.blackValuation(m, moved / std::sqrt(T), S * (1.0 + x)).value;
            };
            const Real ds = S * spotBump;
            const Real up = value(spotBump), mid = value(0.0), down = value(-spotBump);
            return FxVanillaRepricer::Valuation{mid, (up - down) / (2.0 * ds),
                                                (up - 2.0 * mid + down) / (ds * ds)};
        };
        const auto base = valuation(pricer.market());
        const Real vanna = vannaFromDeltas(
            pricer, volBump, [&](const FxPairMarket& m) { return valuation(m).delta; });
        return {base.delta, base.gamma, vanna};
    }

}
