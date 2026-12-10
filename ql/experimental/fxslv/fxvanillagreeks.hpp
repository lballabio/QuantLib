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

/*! \file fxvanillagreeks.hpp
    \brief FX vanilla option risk metrics via bump-and-reval finite differences.
*/

#ifndef quantlib_fx_vanilla_greeks_hpp
#define quantlib_fx_vanilla_greeks_hpp

#include <ql/instruments/vanillaoption.hpp>
#include <ql/methods/finitedifferences/meshers/fdmmesher.hpp>
#include <ql/processes/blackscholesprocess.hpp>
#include <ql/experimental/fxslv/fxgreekcalculator.hpp>
#include <ql/experimental/fxslv/fxgreekmodel.hpp>
#include <ql/experimental/fxslv/fxlocalvolsurface.hpp>
#include <ql/experimental/fxslv/fxpairmarket.hpp>
#include <ql/experimental/fxslv/fxriskengine.hpp>
#include <ql/termstructures/volatility/equityfx/fixedlocalvolsurface.hpp>
#include <iostream>
#include <string>
#include <utility>
#include <vector>

namespace QuantLib {

    //! Premium-adjusted delta-type greeks of an FX vanilla position.
    /*!
        When the premium is paid in the foreign (base) currency, e.g. USD/JPY
        with the premium in USD, or EUR/USD with the premium in EUR, the
        value that matters is the value in that currency, \f$ W = V/S \f$, and
        the delta is the base-currency amount that hedges it:
        \f$ S\,\partial W/\partial S = \partial V/\partial S - V/S \f$, the
        plain delta less the premium, which is itself a spot exposure.  In
        the units of FxVanillaGreeks:
        \li \c spotDelta \f$ = N(\partial V/\partial S - V/S) \f$,
              i.e. FxVanillaGreeks::spotDelta \f$ - \f$ \c npv / \f$ S \f$;
        \li \c fwdDelta  \f$ = \f$ \c spotDelta / \f$ B_f \f$, the same
              hedge in forwards to the option's delivery, which is
              \f$ N F\,\partial(V_F/F)/\partial F \f$ on the forward value
              \f$ V_F = V/B_d \f$; (K/F) N(d2) for a unit call under Black;
        \li \c spotGamma: the change of \c spotDelta per 1% spot move,
              \f$ N(\partial^2 V/\partial S^2 - (\partial V/\partial S)/S
              + V/S^2)\,0.01\,S \f$;
        \li \c fwdGamma  \f$ = \f$ \c spotGamma / \f$ B_f \f$, the change
              of \c fwdDelta per 1% forward move;
        \li \c vanna: the change of \c spotDelta per 1% vol move, i.e.
              FxVanillaGreeks::vanna \f$ - \f$ \c vega / \f$ S \f$.

        Unlike the plain ones, these greeks do not satisfy simple put-call
        parity: since \f$ C - P = S B_f - K B_d \f$, the call's
        premium-adjusted spot delta exceeds the put's by \f$ N K B_d/S \f$,
        and its gamma falls short of the put's by \f$ 0.01\,N K B_d/S \f$.
        A call's premium-adjusted gamma is negative deep in the money.

        Values, vega and the other greeks do not depend on the premium
        currency, and are those of FxVanillaGreeks.
    */
    struct FxPremiumAdjustedGreeks {
        Real spotDelta;
        Real fwdDelta;
        Real spotGamma;
        Real fwdGamma;
        Real vanna;
    };

    //! Risk metrics for a single FX vanilla option position.
    /*!
        Values are in domestic currency and deltas are amounts of foreign
        (base) currency, all for the position's \c notional \f$ N \f$ in
        foreign currency.  Deltas are exposures: a positive delta is long
        foreign currency, hedged by selling that amount.

        Units, with EUR/USD as example (notional in EUR, premium in USD):
        \li \c npv        — USD, present value
        \li \c spotDelta  — EUR, \f$ N\,\partial V/\partial S \f$: the amount
                              of EUR, bought or sold spot, that hedges the
                              position
        \li \c fwdDelta   — EUR, the same hedge in forwards to the option's
                              delivery, \f$ N\,\partial V_F/\partial F \f$ on
                              the forward value \f$ V_F = V/B_d \f$, i.e.
                              \c spotDelta / \f$ B_f \f$; N(d1) per unit of
                              call notional under Black
        \li \c spotGamma  — EUR, the change of \c spotDelta per 1% spot move
        \li \c fwdGamma   — EUR, the change of \c fwdDelta per 1% forward
                              move (= \c spotGamma / \f$ B_f \f$)
        \li \c theta      — USD over the roll of the market to its next business
                              day (see FxPairMarket::rolled())
        \li \c vega       — USD per 1% (100 bp) parallel ATM vol move
        \li \c rega       — USD per 0.1% 1M-equivalent RR move
        \li \c sega       — USD per 0.01% 1M-equivalent BF move
        \li \c vanna      — EUR, the change of \c spotDelta per 1% ATM vol move
        \li \c navva      — USD, the change of \c vega per 1% spot move
        \li \c volga      — USD, the change of \c vega per 1% ATM vol move
        \li \c premiumAdjusted — delta, gamma and vanna for a premium paid
                              in EUR (see FxPremiumAdjustedGreeks)

        Here \f$ B_d \f$ and \f$ B_f \f$ are the domestic and settlement
        foreign discount factors to the expiry, with the forward
        \f$ F = S B_f/B_d \f$.

        \note \c vanna and \c navva are the mixed derivative
        \f$ \partial^2 V/(\partial S\,\partial\sigma) \f$ in different units:
        vanna is the vol sensitivity of the delta, in EUR; navva the spot
        sensitivity of the vega, in USD per 1% spot move.  So
        \f$ \text{navva} = 0.01\,S \times \text{vanna} \f$: about a hundredth
        of it for EUR/USD, 1.5 times it for USD/JPY at 150.  That holds
        when moving spot and moving vol commute, as when the quotes are
        held as spot moves; when the quotes move with spot, the delta of
        a vol-shifted market and the vega of a spot-moved one are
        different derivatives (fxVanillaGreeks()).
    */
    struct FxVanillaGreeks {
        Real npv;
        Real spotDelta;
        Real fwdDelta;
        Real spotGamma;
        Real fwdGamma;
        Real theta;
        Real vega;
        Real rega;
        Real sega;
        Real vanna;
        Real navva;
        Real volga;
        //! The delta-type greeks with the premium in foreign currency.
        FxPremiumAdjustedGreeks premiumAdjusted;
    };

    //! The greeks of an FX vanilla, scaled from its sensitivities (FxRiskEngine)
    /*! The changes are found by name: spot is the one whose name starts
        with "spot" (FxSpotChange, relative), and the others are
        "parallel ATM", "risk reversals", "butterflies" (the shifts of
        fxStandardChanges()) and "roll".  Vanna is the cross term of spot
        and the parallel ATM change, the derivative along spot on the
        vol-shifted markets, and navva the other way round
        (fxVanillaCrossTerms(), FxSensitivities::second).  A greek
        whose change, or cross term, is not in the sensitivities is
        Null<Real>(), and so are the premium-adjusted greeks built from
        it.

        With \f$ h_S \f$ the relative spot change and \f$ \sigma \f$ the
        parallel ATM vol:
        - spotDelta \f$ = (\partial V/\partial h_S)/S \f$, spotGamma
          \f$ = (\partial^2 V/\partial h_S^2)/S^2 \times 0.01\,S \f$, and
          the forward ones divided by \f$ B_f \f$ to the expiry;
        - vega \f$ = 0.01\,\partial V/\partial\sigma \f$, volga
          \f$ = 10^{-4}\,\partial^2 V/\partial\sigma^2 \f$, vanna
          \f$ = 0.01\,(\partial^2 V/\partial h_S\,\partial\sigma)/S \f$,
          navva \f$ = 10^{-4}\,\partial^2 V/\partial\sigma\,\partial h_S \f$, which
          is \f$ 0.01\,S \times \f$ vanna when the spot change commutes
          with the vol change (it holds the quotes);
        - rega and sega the derivatives along the risk-reversal and
          butterfly changes times \c rrScale and \c bfScale, the 1M
          quote move they are quoted per;
        - theta the change of the value over the roll's step.
    */
    FxVanillaGreeks fxVanillaGreeks(const FxSensitivities& sensitivities,
                                    const FxPairMarket& market,
                                    const Date& expiry,
                                    Real rrScale = 0.001,
                                    Real bfScale = 0.001);

    //! The cross terms fxVanillaGreeks() needs: spot and the parallel ATM change, either way round
    /*! Ordered pairs of indices into the changes of the given names (see
        FxRiskEngine::sensitivities()); none if either change is missing.
    */
    std::vector<std::pair<Size, Size>> fxVanillaCrossTerms(const std::vector<std::string>& names);

    //! FX vanilla option risk calculator via bump-and-reval.
    /*!
        Prices a \c VanillaOption on an FX pair's market (FxPairMarket) and
        computes the standard FX option risk metrics.  Each bump is a new
        market, built from the bumped quotes (FxPairMarket::withSpot(),
        FxPairMarket::withQuotes()), so that nothing is mutated: the market
        given, and anything else built from it, is left as it was.  Pricing
        is on the market's trading-time clock (FxPairMarket::blackProcess(),
        FxPairMarket::localVolProcess()).

        <b>Greeks at fixed spot</b> (value, vega, volga, theta, rega, sega)
        do not depend on the model (FxGreekModel).  For a European option
        they are the smile's: Black at the implied vol the surface gives the
        option, the surface rebuilt from each bumped set of quotes.  Local
        vol, rebuilt from the same surface, would reprice the option, and add
        only the error of its finite differences, which second differences
        such as volga amplify by \f$ 1/\text{volBump}^2 \f$ and theta takes
        from the change of grid between today's market and the rolled one.
        With early exercise they are local vol's, by finite differences.

        <b>Spot greeks</b> (delta, gamma, vanna, and navva) are the model's
        (FxGreekModel): how the smile moves with spot is a choice separate
        from the smile, made by passing a model to calculate(), e.g.
        FxStickyDeltaGreekModel (the default), FxStickyStrikeGreekModel,
        FxFrozenLocalVolGreekModel, or FxSurfaceDynamicsGreekModel for the
        Bartlett greeks of a SABR or cost-model smile.  A model is an
        object and may carry state, such as a calibration or a historical
        skew stickiness ratio.  Models that move a single implied vol need
        a European option.

        <b>Scaling conventions</b> (see FxVanillaGreeks):
        - Deltas are hedge amounts in foreign currency; gammas are their
          changes per 1% move in the respective rate.
        - Vega, vanna, volga are per 1% (100 bp) absolute vol move, by central
          differences over a parallel bump of the ATM quotes (\c volBump).
        - Rega bumps each RR pillar by \f$ \text{rrBump} \times \sqrt{T_{1M}/T_i} \f$,
          so the 1M pillar moves by \c rrBump (default 10 bp) and longer tenors
          move by a smaller amount proportional to \f$ 1/\sqrt{T} \f$.
        - Sega bumps each BF pillar similarly with \c bfBump (default 10 bp at 1M).
        - Theta is the P&L of the roll of the market to the next business
          day of its calendar, the option repriced on the rolled market
          (FxPairMarket::rolled()).  Holding today's surface fixed while the
          date moves is not defined: the surface is anchored to today's date.

        \ingroup vanillaengines
    */
    class FxVanillaBumpRisk {
      public:
        /*! \param option            Vanilla option to price.
            \param market            the pair's market; its as-of date must be
                                     the evaluation date when calculating.
            \param notional          Option notional in foreign currency.
            \param spotBump          Relative spot bump for sticky-delta delta,
                                     gamma and vanna (e.g. 0.001).
            \param volBump           Absolute ATM vol bump for vega/vanna/volga.
            \param rrBump            Reference (1M) RR bump for rega; other tenors
                                     scale as \f$ \text{rrBump}\,\sqrt{T_{1M}/T_i}\f$.
            \param bfBump            Reference (1M) BF bump for sega.
            \param tGrid             FD time steps (frozen local vol, early exercise).
            \param xGrid             FD spot grid points (frozen local vol, early
                                     exercise).
            \param lvTimePts         Time points of the local vol grid of
                                     calculate(FxGreekModel::Type) with
                                     FxGreekModel::FrozenLocalVol (see
                                     FxFrozenLocalVolGreekModel).
            \param lvStrikePts       Strike points of that grid.
            \param lvStrikeSpread    Half-width of that grid's strikes in units of
                                     \f$ \sigma_{ATM}\sqrt{T} \f$.
        */
        FxVanillaBumpRisk(ext::shared_ptr<VanillaOption> option,
                          FxPairMarket market,
                          Real notional = 1.0e6,
                          Real spotBump = 0.001,
                          Real volBump = 0.01,
                          Real rrBump = 0.001,
                          Real bfBump = 0.001,
                          Size tGrid = 100,
                          Size xGrid = 100,
                          Size lvTimePts = 25,
                          Size lvStrikePts = 50,
                          Real lvStrikeSpread = 3.5);

        //! Use the given volatility where Dupire local vol is not defined.
        /*! By default there is none, and pricing fails there; the number
            of substitutions in the base market's local vol is reported by
            localVolFallbacks().
        */
        void setLocalVolFallback(Volatility fallbackVol);
        //! Number of times the base market's local vol used the fallback.
        Size localVolFallbacks() const { return localVol_->fallbacks(); }

        //! All the greeks, the spot greeks those of the given model.
        FxVanillaGreeks calculate(const FxGreekModel& model) const;
        //! All the greeks, the spot greeks those of a common model
        /*! As built by makeFxGreekModel(), except that the frozen local vol
            grid is the one given to the constructor.
        */
        FxVanillaGreeks calculate(FxGreekModel::Type model = FxGreekModel::StickyDelta) const;

        //! Build a \c FixedLocalVolSurface by sampling the Dupire local vol on a grid.
        ext::shared_ptr<FixedLocalVolSurface>
        buildFixedLocalVolSurface(const std::vector<Time>& times,
                                  const std::vector<Real>& strikes) const;

        //! Print a table comparing Dupire vs. \c FixedLocalVolSurface local vol values.
        void printLocalVolComparison(const std::vector<Time>& times,
                                     const std::vector<Real>& strikes,
                                     std::ostream& out = std::cout) const;

        //! Fast paths, asked in turn before bumping
        /*! Each half of the greeks (at fixed spot, and the model's spot
            greeks) comes from the first calculator that handles it for
            this position, model and bumps
            (FxVanillaGreekCalculator::handlesSmileGreeks(),
            FxVanillaGreekCalculator::handlesSpotGreeks()), and is bumped
            otherwise.  A calculator such as FxBlackGreekCalculator can be
            shared by every position on its market.
        */
        void setGreekCalculators(std::vector<ext::shared_ptr<FxVanillaGreekCalculator>> calculators);

        const FxPairMarket& market() const { return market_; }

      private:
        // the greeks at fixed spot, bumped: with Black on the smile (European)
        // or local vol (early exercise)
        FxSmileGreeks smileGreeks(const FxVanillaRepricer& pricer) const;
        FxVanillaGreeks scaled(const FxSmileGreeks& smile, const FxSpotGreeks& spot) const;

        // today's market with its RR (or BF) pillars shifted, see rega/sega
        FxPairMarket withSmileShifted(bool riskReversals, Real sign) const;
        FxGreekBumps bumps() const;
        // P&L of the roll of the market to its next business day, from today's value
        Real rollTheta(const FxVanillaRepricer& pricer) const;

        ext::shared_ptr<VanillaOption> option_;
        FxPairMarket market_;
        Real notional_;
        Real spotBump_, volBump_, rrBump_, bfBump_;
        Size tGrid_, xGrid_;
        Size lvTimePts_, lvStrikePts_;
        Real lvStrikeSpread_;
        Volatility localVolFallback_ = Null<Volatility>();
        // the base market's local vol, for the fallback count and sampling
        ext::shared_ptr<FxLocalVolSurface> localVol_;
        std::vector<ext::shared_ptr<FxVanillaGreekCalculator>> calculators_;
    };

}

#endif
