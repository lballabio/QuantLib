/* -*- mode: c++; tab-width: 4; indent-tabs-mode: nil; c-basic-offset: 4 -*- */

/*
 Copyright (C) 2025 Raghav Subbarao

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

#include <ql/experimental/fxslv/fxvanillagreeks.hpp>
#include <algorithm>
#include <ql/exercise.hpp>
#include <ql/pricingengines/vanilla/analyticeuropeanengine.hpp>
#include <ql/pricingengines/vanilla/fdblackscholesvanillaengine.hpp>
#include <ql/methods/finitedifferences/meshers/fdmblackscholesmesher.hpp>
#include <ql/methods/finitedifferences/meshers/fdmmeshercomposite.hpp>
#include <ql/methods/finitedifferences/solvers/fdmbackwardsolver.hpp>
#include <ql/methods/finitedifferences/solvers/fdmblackscholessolver.hpp>
#include <ql/methods/finitedifferences/stepconditions/fdmstepconditioncomposite.hpp>
#include <ql/methods/finitedifferences/utilities/fdminnervaluecalculator.hpp>
#include <ql/methods/finitedifferences/utilities/fdmtimedepdirichletboundary.hpp>
#include <ql/termstructures/volatility/equityfx/blackconstantvol.hpp>
#include <ql/time/calendars/nullcalendar.hpp>
#include <ql/settings.hpp>
#include <ql/quotes/simplequote.hpp>
#include <ql/time/daycounters/actual365fixed.hpp>
#include <cmath>
#include <iomanip>
#include <sstream>
#include <utility>

namespace QuantLib {

    namespace {
        // Reference tenor for rega/sega time-scaling: 1 month.
        const Real T_1M = 1.0 / 12.0;

        // Finite-difference Black-Scholes engine on a given spot mesher, as
        // FdBlackScholesVanillaEngine prices but for the grid: that engine
        // sizes its grid from the market it prices, so that each bump of the
        // market would reprice on a different grid, and second differences
        // such as volga take the change of grid for a sensitivity.  Besides the
        // value, it reports the solver's delta and gamma at the process's spot,
        // from the spline of the solution on the grid.
        class FixedMeshFdBlackScholesEngine : public VanillaOption::engine {
          public:
            FixedMeshFdBlackScholesEngine(ext::shared_ptr<GeneralizedBlackScholesProcess> process,
                                          ext::shared_ptr<FdmMesher> mesher,
                                          Size tGrid,
                                          bool localVol)
            : process_(std::move(process)), mesher_(std::move(mesher)), tGrid_(tGrid),
              localVol_(localVol) {
                registerWith(process_);
            }

            void calculate() const override {
                const auto payoff = ext::dynamic_pointer_cast<StrikedTypePayoff>(arguments_.payoff);
                QL_REQUIRE(payoff, "non-striked payoff given");
                const Time maturity = process_->time(arguments_.exercise->lastDate());
                const auto calculator = ext::make_shared<FdmLogInnerValue>(payoff, mesher_, 0);
                const auto conditions = FdmStepConditionComposite::vanillaComposite(
                    DividendSchedule(), arguments_.exercise, mesher_, calculator,
                    process_->riskFreeRate()->referenceDate(),
                    process_->riskFreeRate()->dayCounter());
                const FdmSolverDesc solverDesc = {mesher_,    boundaries(*payoff, maturity),
                                                  conditions, calculator,
                                                  maturity,   tGrid_,
                                                  0};
                // no overwrite of failed local vols: a failure is an error,
                // not a number to substitute
                const FdmBlackScholesSolver solver(
                    Handle<GeneralizedBlackScholesProcess>(process_), payoff->strike(), solverDesc,
                    FdmSchemeDesc::Douglas(), localVol_, -Null<Real>());
                const Real spot = process_->x0();
                results_.value = solver.valueAt(spot);
                results_.delta = solver.deltaAt(spot);
                results_.gamma = solver.gammaAt(spot);
            }

          private:
            /* Dirichlet conditions at both edges of the log-spot grid, set
               to the option's asymptotic value there: zero where it is out
               of the money, the discounted forward intrinsic value where it
               is in (at least the spot intrinsic value under early
               exercise).  Without them QuantLib's operator has zero rows on
               the boundary, which in x = ln S leaves an error of
               sigma^2 S / 2 per unit time in the value there; with the wing
               local vols of a smile that error reaches the centre of the
               grid and breaks put-call parity of gamma.  The time the
               scheme passes is process time from today. */
            FdmBoundaryConditionSet boundaries(const StrikedTypePayoff& payoff,
                                               Time maturity) const {
                using Side = FdmTimeDepDirichletBoundary::Side;
                const Array& x = mesher_->locations(0);
                const Real sMin = std::exp(x[0]), sMax = std::exp(x[x.size() - 1]);
                const Real strike = payoff.strike();
                const bool american = arguments_.exercise->type() != Exercise::European;
                const auto foreign = process_->dividendYield();
                const auto domestic = process_->riskFreeRate();
                const Real phi = payoff.optionType() == Option::Call ? 1.0 : -1.0;
                auto itmValue = [=](Real s) {
                    return std::function<Real(Real)>([=](Time t) {
                        const Real fwd =
                            phi * (s * foreign->discount(maturity) / foreign->discount(t) -
                                   strike * domestic->discount(maturity) / domestic->discount(t));
                        return american ? std::max(fwd, phi * (s - strike)) : fwd;
                    });
                };
                const auto zero = std::function<Real(Real)>([](Time) { return 0.0; });
                const bool call = phi > 0.0;
                return {ext::make_shared<FdmTimeDepDirichletBoundary>(
                            mesher_, call ? zero : itmValue(sMin), 0, Side::Lower),
                        ext::make_shared<FdmTimeDepDirichletBoundary>(
                            mesher_, call ? itmValue(sMax) : zero, 0, Side::Upper)};
            }

            ext::shared_ptr<GeneralizedBlackScholesProcess> process_;
            ext::shared_ptr<FdmMesher> mesher_;
            Size tGrid_;
            bool localVol_;
        };
    }

    FxVanillaBumpRisk::FxVanillaBumpRisk(ext::shared_ptr<VanillaOption> option,
                                         FxPairMarket market,
                                         Real notional,
                                         Real spotBump,
                                         Real volBump,
                                         Real rrBump,
                                         Real bfBump,
                                         Size tGrid,
                                         Size xGrid,
                                         Size lvTimePts,
                                         Size lvStrikePts,
                                         Real lvStrikeSpread)
    : option_(std::move(option)), market_(std::move(market)), notional_(notional),
      spotBump_(spotBump), volBump_(volBump), rrBump_(rrBump), bfBump_(bfBump), tGrid_(tGrid),
      xGrid_(xGrid), lvTimePts_(lvTimePts), lvStrikePts_(lvStrikePts),
      lvStrikeSpread_(lvStrikeSpread) {
        QL_REQUIRE(option_ != nullptr, "null option");
        QL_REQUIRE(spotBump_ > 0.0 && volBump_ > 0.0, "spot and vol bumps must be positive");
        QL_REQUIRE(lvTimePts_ >= 2, "lvTimePts must be at least 2");
        QL_REQUIRE(lvStrikePts_ >= 2, "lvStrikePts must be at least 2");
        QL_REQUIRE(lvStrikeSpread_ > 0.0, "lvStrikeSpread must be positive");
        setLocalVolFallback(Null<Volatility>());
    }

    void FxVanillaBumpRisk::setLocalVolFallback(Volatility fallbackVol) {
        localVolFallback_ = fallbackVol;
        localVol_ = ext::dynamic_pointer_cast<FxLocalVolSurface>(
            market_.localVolProcess(fallbackVol)->localVolatility().currentLink());
        QL_ENSURE(localVol_, "the market's local vol is not an FxLocalVolSurface");
    }

    ext::shared_ptr<FdmMesher> FxVanillaBumpRisk::makeMesher(
        const ext::shared_ptr<GeneralizedBlackScholesProcess>& proc) const {
        // the grid FdBlackScholesVanillaEngine would use for this market
        const auto payoff = ext::dynamic_pointer_cast<StrikedTypePayoff>(option_->payoff());
        QL_REQUIRE(payoff, "non-striked payoff given");
        const Time maturity = proc->time(option_->exercise()->lastDate());
        return ext::make_shared<FdmMesherComposite>(ext::make_shared<FdmBlackScholesMesher>(
            xGrid_, proc, maturity, payoff->strike(), Null<Real>(), Null<Real>(), 0.0001, 1.5,
            std::pair<Real, Real>(payoff->strike(), 0.1)));
    }

    FxVanillaBumpRisk::Valuation
    FxVanillaBumpRisk::valuation(const ext::shared_ptr<GeneralizedBlackScholesProcess>& process,
                                 bool localVol,
                                 const ext::shared_ptr<FdmMesher>& mesher) const {
        return valuation(*option_, process, localVol, mesher);
    }

    FxVanillaBumpRisk::Valuation
    FxVanillaBumpRisk::valuation(VanillaOption& option,
                                 const ext::shared_ptr<GeneralizedBlackScholesProcess>& process,
                                 bool localVol,
                                 const ext::shared_ptr<FdmMesher>& mesher) const {
        if (localVol)
            option.setPricingEngine(
                ext::make_shared<FixedMeshFdBlackScholesEngine>(process, mesher, tGrid_, true));
        else
            option.setPricingEngine(ext::make_shared<AnalyticEuropeanEngine>(process));
        return {option.NPV() * notional_, option.delta() * notional_,
                option.gamma() * notional_};
    }

    Real FxVanillaBumpRisk::value(const FxPairMarket& market,
                                  bool localVol,
                                  const ext::shared_ptr<FdmMesher>& mesher) const {
        return valuation(localVol ? market.localVolProcess(localVolFallback_)
                                  : market.blackProcess(),
                         localVol, mesher)
            .value;
    }

    Real FxVanillaBumpRisk::rollTheta(bool localVol, Real todaysValue) const {
        const Date next = market_.conventions().settlement().calendar().advance(
            market_.asOf(), 1, Days);
        // the rolled market is built, and priced, on its own date
        struct EvaluationDateRestorer {
            Date date = Settings::instance().evaluationDate();
            ~EvaluationDateRestorer() { Settings::instance().evaluationDate() = date; }
        } restorer;
        Settings::instance().evaluationDate() = next;
        const FxPairMarket rolled = market_.rolled(next);
        // a market of its own, on a grid of its own
        const auto mesher = localVol ? makeMesher(rolled.blackProcess()) : nullptr;
        const auto process =
            localVol ? rolled.localVolProcess(localVolFallback_) : rolled.blackProcess();
        // an exercise window open today opens on the rolled date instead:
        // the rolled market's clock does not reach back to today
        const auto exercise = ext::dynamic_pointer_cast<AmericanExercise>(option_->exercise());
        if (exercise && exercise->dates().front() < next) {
            VanillaOption rolledOption(
                ext::dynamic_pointer_cast<StrikedTypePayoff>(option_->payoff()),
                ext::make_shared<AmericanExercise>(next, exercise->lastDate(),
                                                   exercise->payoffAtExpiry()));
            return valuation(rolledOption, process, localVol, mesher).value - todaysValue;
        }
        return valuation(process, localVol, mesher).value - todaysValue;
    }

    std::pair<std::vector<Time>, std::vector<Real>> FxVanillaBumpRisk::buildLvGrid() const {
        const Date expiry = option_->exercise()->lastDate();
        const Time T = market_.blackProcess()->time(expiry);
        QL_REQUIRE(T > 0.0, "option has expired; cannot build local vol grid");

        const std::vector<Volatility>& atms = market_.quotes().atms;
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
        std::vector<Time> times(lvTimePts_);
        for (Size i = 0; i < lvTimePts_; ++i)
            times[i] = T * (i + 1.0) / static_cast<Real>(lvTimePts_);
        times.back() = T - eps;
        for (const Date& pillar : market_.pillars()) {
            const Time tp = market_.blackProcess()->time(pillar);
            if (tp > 2.0 * eps && tp < T - 2.0 * eps) {
                times.push_back(tp - eps);
                times.push_back(tp + eps);
            }
        }
        std::sort(times.begin(), times.end());

        const Real S = market_.spot();
        const Real halfWidth = lvStrikeSpread_ * avgAtm * std::sqrt(T);
        std::vector<Real> strikes(lvStrikePts_);
        for (Size j = 0; j < lvStrikePts_; ++j) {
            const Real u = 2.0 * j / static_cast<Real>(lvStrikePts_ - 1) - 1.0;
            strikes[j] = S * std::exp(halfWidth * u);
        }

        return {times, strikes};
    }

    ext::shared_ptr<FixedLocalVolSurface>
    FxVanillaBumpRisk::frozenLocalVol(const FxPairMarket& market,
                                      const std::vector<Time>& times,
                                      const std::vector<Real>& strikes) const {
        const auto lv = market.localVolProcess(localVolFallback_)->localVolatility();
        auto lvMatrix = ext::make_shared<Matrix>(strikes.size(), times.size());
        for (Size ti = 0; ti < times.size(); ++ti)
            for (Size si = 0; si < strikes.size(); ++si)
                (*lvMatrix)[si][ti] = lv->localVol(times[ti], strikes[si], true);
        auto result = ext::make_shared<FixedLocalVolSurface>(
            market.asOf(), times, strikes, lvMatrix,
            market.tradingTimeDayCounter());
        result->enableExtrapolation();
        return result;
    }

    std::ostream& operator<<(std::ostream& out, FxGreekModel model) {
        switch (model) {
          case FxGreekModel::StickyStrike:
            return out << "sticky strike";
          case FxGreekModel::StickyDelta:
            return out << "sticky delta";
          case FxGreekModel::FrozenLocalVol:
            return out << "frozen local vol";
          default:
            QL_FAIL("unknown FX greek model");
        }
    }

    FxPairMarket FxVanillaBumpRisk::withAtmsShifted(const FxPairMarket& market, Real shift) {
        FxVolQuotes q = market.quotes();
        for (auto& atm : q.atms)
            atm += shift;
        return market.withQuotes(q);
    }

    FxPairMarket FxVanillaBumpRisk::withSmileShifted(bool riskReversals, Real sign) const {
        // each pillar by the bump times sqrt(T_1M / T_pillar): the 1M pillar
        // moves by the bump and longer tenors by less
        FxVolQuotes q = market_.quotes();
        const Actual365Fixed dc;
        for (Size i = 0; i < market_.pillars().size(); ++i) {
            const Time t = dc.yearFraction(market_.asOf(), market_.pillars()[i]);
            const Real bump = sign * (riskReversals ? rrBump_ : bfBump_) * std::sqrt(T_1M / t);
            for (auto& v : riskReversals ? q.riskReversals[i] : q.butterflies[i])
                v += bump;
        }
        return market_.withQuotes(q);
    }

    FxVanillaBumpRisk::SmileGreeks
    FxVanillaBumpRisk::smileGreeks(bool localVol, const ext::shared_ptr<FdmMesher>& mesher) const {
        // spot fixed: the surface as it stands, whatever the model, rebuilt
        // from each bumped set of quotes
        auto V = [&](const FxPairMarket& m) { return value(m, localVol, mesher); };
        const Real dv = volBump_;
        SmileGreeks g;
        g.value = V(market_);
        const Real up = V(withAtmsShifted(market_, +dv)), down = V(withAtmsShifted(market_, -dv));
        g.vega = (up - down) / (2.0 * dv);
        g.volga = (up - 2.0 * g.value + down) / (dv * dv);
        g.theta = rollTheta(localVol, g.value);
        g.rega = (V(withSmileShifted(true, +1.0)) - V(withSmileShifted(true, -1.0))) / 2.0;
        g.sega = (V(withSmileShifted(false, +1.0)) - V(withSmileShifted(false, -1.0))) / 2.0;
        return g;
    }

    FxVanillaBumpRisk::SpotGreeks FxVanillaBumpRisk::stickyStrikeGreeks() const {
        // Black at the option's implied vol, read from a market's surface
        // and held as spot moves
        const auto payoff = ext::dynamic_pointer_cast<StrikedTypePayoff>(option_->payoff());
        QL_REQUIRE(payoff, "non-striked payoff given");
        const Date expiry = option_->exercise()->lastDate();
        auto atTheVolOf = [&](const FxPairMarket& m) {
            const Volatility vol = m.volSurface()->blackVol(expiry, payoff->strike(), true);
            const auto black = m.blackProcess();
            return valuation(ext::make_shared<GeneralizedBlackScholesProcess>(
                                 black->stateVariable(), black->dividendYield(),
                                 black->riskFreeRate(),
                                 Handle<BlackVolTermStructure>(ext::make_shared<BlackConstantVol>(
                                     m.asOf(), NullCalendar(), vol, m.tradingTimeDayCounter()))),
                             false, nullptr);
        };
        const Valuation base = atTheVolOf(market_);
        const Real dv = volBump_;
        const Real vanna = (atTheVolOf(withAtmsShifted(market_, +dv)).delta -
                            atTheVolOf(withAtmsShifted(market_, -dv)).delta) /
                           (2.0 * dv);
        return {base.delta, base.gamma, vanna};
    }

    FxVanillaBumpRisk::SpotGreeks
    FxVanillaBumpRisk::stickyDeltaGreeks(bool localVol,
                                         Real todaysValue,
                                         const ext::shared_ptr<FdmMesher>& mesher) const {
        // markets rebuilt from the same quotes at the bumped spots: the smile
        // re-anchors in delta there
        auto V = [&](const FxPairMarket& m) { return value(m, localVol, mesher); };
        const Real S = market_.spot(), ds = S * spotBump_, dv = volBump_;
        const FxPairMarket up = market_.withSpot(S + ds), down = market_.withSpot(S - ds);
        const Real Vup = V(up), Vdn = V(down);
        const Real vanna = (V(withAtmsShifted(up, +dv)) - V(withAtmsShifted(up, -dv)) -
                            V(withAtmsShifted(down, +dv)) + V(withAtmsShifted(down, -dv))) /
                           (4.0 * ds * dv);
        return {(Vup - Vdn) / (2.0 * ds), (Vup - 2.0 * todaysValue + Vdn) / (ds * ds), vanna};
    }

    FxVanillaBumpRisk::SpotGreeks
    FxVanillaBumpRisk::frozenLocalVolGreeks(const ext::shared_ptr<FdmMesher>& mesher) const {
        // local vols frozen in (t, K) at today's spot, for the base, vol+dv
        // and vol-dv surfaces; delta and gamma read from the solution on the
        // grid at today's spot, rather than a spot bump within a cell of it
        auto [times, strikes] = buildLvGrid();
        const auto black = market_.blackProcess();
        auto frozen = [&](const FxPairMarket& m) {
            return valuation(ext::make_shared<GeneralizedBlackScholesProcess>(
                                 black->stateVariable(), black->dividendYield(),
                                 black->riskFreeRate(), black->blackVolatility(),
                                 Handle<LocalVolTermStructure>(frozenLocalVol(m, times, strikes))),
                             true, mesher);
        };
        const Real dv = volBump_;
        const Valuation base = frozen(market_);
        const Real vanna = (frozen(withAtmsShifted(market_, +dv)).delta -
                            frozen(withAtmsShifted(market_, -dv)).delta) /
                           (2.0 * dv);
        return {base.delta, base.gamma, vanna};
    }

    FxVanillaGreeks FxVanillaBumpRisk::scaled(const SmileGreeks& smile,
                                              const SpotGreeks& spot) const {
        // V is in domestic currency for the notional, so dV/dS is an amount
        // of foreign currency: the spot hedge.
        // spotDelta = dV/dS                          (foreign ccy)
        // fwdDelta  = d(V/Bd)/dF = spotDelta / Bf    (foreign ccy, in forwards)
        // spotGamma = d²V/dS² * 0.01*S               (spotDelta change per 1% spot)
        // fwdGamma  = spotGamma / Bf                 (fwdDelta change per 1% fwd)
        // vega      = dV/dσ * 0.01                   (domestic per 1% vol)
        // vanna     = d²V/(dS dσ) * 0.01             (spotDelta change per 1% vol)
        // navva     = d²V/(dS dσ) * 0.01 * 0.01*S    (vega change per 1% spot)
        // volga     = d²V/dσ² * 0.01²                (vega change per 1% vol)
        const Real S = market_.spot();
        const Real pct1S = 0.01 * S;
        const Real Bf = market_.blackProcess()->dividendYield()->discount(
            option_->exercise()->lastDate());

        FxVanillaGreeks r;
        r.npv = smile.value;
        r.spotDelta = spot.delta;
        r.fwdDelta = r.spotDelta / Bf;
        r.spotGamma = spot.gamma * pct1S;
        r.fwdGamma = r.spotGamma / Bf;
        r.theta = smile.theta;
        r.vega = smile.vega * 0.01;
        r.vanna = spot.vanna * 0.01;
        r.navva = r.vanna * pct1S; // the same mixed partial
        r.volga = smile.volga * 0.01 * 0.01;
        r.rega = smile.rega;
        r.sega = smile.sega;

        // the hedge of the value in foreign currency, V/S: delta - V/S, and
        // its derivatives in spot and vol
        FxPremiumAdjustedGreeks& pa = r.premiumAdjusted;
        pa.spotDelta = r.spotDelta - r.npv / S;
        pa.fwdDelta = pa.spotDelta / Bf;
        pa.spotGamma = r.spotGamma - 0.01 * r.spotDelta + 0.01 * r.npv / S;
        pa.fwdGamma = pa.spotGamma / Bf;
        pa.vanna = r.vanna - r.vega / S;
        return r;
    }

    FxVanillaGreeks FxVanillaBumpRisk::calculate(FxGreekModel model) const {
        QL_REQUIRE(Settings::instance().evaluationDate() == market_.asOf(),
                   "the evaluation date (" << Settings::instance().evaluationDate()
                                           << ") must be the market's date (" << market_.asOf()
                                           << ")");
        // A European option is priced by the smile, which local vol rebuilt
        // from the same surface reprices; with early exercise, by local vol
        const bool european = option_->exercise()->type() == Exercise::European;
        QL_REQUIRE(european || model != FxGreekModel::StickyStrike,
                   "sticky-strike greeks need a European option: with early exercise there "
                   "is no single implied vol to hold");
        const bool localVol = !european;

        // one grid, today's, for every bump of the market
        const auto mesher = (localVol || model == FxGreekModel::FrozenLocalVol) ?
                                makeMesher(market_.blackProcess()) :
                                nullptr;

        const SmileGreeks smile = smileGreeks(localVol, mesher);
        switch (model) {
          case FxGreekModel::StickyStrike:
            return scaled(smile, stickyStrikeGreeks());
          case FxGreekModel::StickyDelta:
            return scaled(smile, stickyDeltaGreeks(localVol, smile.value, mesher));
          case FxGreekModel::FrozenLocalVol:
            return scaled(smile, frozenLocalVolGreeks(mesher));
          default:
            QL_FAIL("unknown FX greek model");
        }
    }

    ext::shared_ptr<FixedLocalVolSurface>
    FxVanillaBumpRisk::buildFixedLocalVolSurface(const std::vector<Time>& times,
                                                  const std::vector<Real>& strikes) const 
    {
        QL_REQUIRE(!times.empty(), "time grid is empty");
        QL_REQUIRE(!strikes.empty(), "strike grid is empty");

        auto lvMatrix = ext::make_shared<Matrix>(strikes.size(), times.size());
        for (Size ti = 0; ti < times.size(); ++ti)
            for (Size si = 0; si < strikes.size(); ++si)
                (*lvMatrix)[si][ti] = localVol_->localVol(times[ti], strikes[si], true);

        return ext::make_shared<FixedLocalVolSurface>(
            market_.asOf(), times, strikes, lvMatrix,
            market_.tradingTimeDayCounter());
    }

    void FxVanillaBumpRisk::printLocalVolComparison(const std::vector<Time>& times,
                                                     const std::vector<Real>& strikes,
                                                     std::ostream& out) const {
        const Size nT = times.size();
        const Size nK = strikes.size();

        // Dupire local vols, or the cells where they fail or fall back
        std::vector<std::vector<Real>> dupire(nK, std::vector<Real>(nT, Null<Real>()));
        std::vector<std::vector<bool>> fellBack(nK, std::vector<bool>(nT, false));
        std::vector<std::string> errors;
        Size nFallbacks = 0;
        for (Size si = 0; si < nK; ++si) {
            for (Size ti = 0; ti < nT; ++ti) {
                try {
                    const Size before = localVol_->fallbacks();
                    dupire[si][ti] = localVol_->localVol(times[ti], strikes[si], true);
                    if (localVol_->fallbacks() > before) {
                        fellBack[si][ti] = true;
                        ++nFallbacks;
                    }
                } catch (Error& e) {
                    if (errors.empty())
                        errors.emplace_back(e.what());
                    else
                        errors.emplace_back();
                }
            }
        }
        ext::shared_ptr<FixedLocalVolSurface> fixedLV;
        if (errors.empty()) {
            fixedLV = buildFixedLocalVolSurface(times, strikes);
            fixedLV->enableExtrapolation();
        }

        const int wt = 10;
        const int wv = 9;
        const int wk = 8;

        out << "\n--- Local vol surface: Dupire (D) vs FixedLocalVolSurface (F) ---\n";
        out << "(err on a D row = Dupire failed there; * = the fallback vol was used)\n";
        out << std::setw(wk) << "K\\t";
        for (Time t : times)
            out << std::setw(wt) << std::fixed << std::setprecision(2) << t;
        out << "\n" << std::string(wk + wt * nT, '-') << "\n";

        for (Size si = 0; si < nK; ++si) {
            const Real K = strikes[si];
            out << std::setw(wk - 1) << std::fixed << std::setprecision(4) << K << "D";
            for (Size ti = 0; ti < nT; ++ti) {
                std::ostringstream cell;
                if (dupire[si][ti] == Null<Real>())
                    cell << "err";
                else
                    cell << std::fixed << std::setprecision(2) << dupire[si][ti] * 100.0
                         << (fellBack[si][ti] ? "*" : "");
                out << std::setw(wv) << cell.str();
            }
            out << "\n";

            if (fixedLV) {
                out << std::setw(wk - 1) << std::fixed << std::setprecision(4) << K << "F";
                for (Size ti = 0; ti < nT; ++ti)
                    out << std::setw(wv) << std::fixed << std::setprecision(2)
                        << fixedLV->localVol(times[ti], K, true) * 100.0;
                out << "\n";
            }
            out << "\n";
        }

        if (errors.empty() && nFallbacks == 0) {
            out << "\nDupire local vol defined on the whole grid.\n";
        } else if (errors.empty()) {
            out << "\nDupire local vol not defined at " << nFallbacks << " / " << nT * nK
                << " cells, where the fallback vol was used.\n";
        } else {
            out << "\nDupire failed at " << errors.size() << " / " << nT * nK
                << " cells; the first error was:\n  " << errors.front() << "\n";
        }
    }

}
