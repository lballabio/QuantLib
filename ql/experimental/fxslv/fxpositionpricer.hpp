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

/*! \file fxpositionpricer.hpp
    \brief The value of an FX position in a pair's market, for the risk engine (FxRiskEngine)
*/

#ifndef quantlib_fx_position_pricer_hpp
#define quantlib_fx_position_pricer_hpp

#include <ql/experimental/fxslv/fxpairmarket.hpp>
#include <ql/instruments/vanillaoption.hpp>
#include <ql/methods/finitedifferences/meshers/fdmmesher.hpp>
#include <ql/termstructures/volatility/equityfx/fixedlocalvolsurface.hpp>
#include <vector>

namespace QuantLib {

    //! A European option priced with Black at the vol of a market's smile
    /*! What the analytic path of the risk engine needs: the value is
        \f$ N B_d\,\text{Black}(F, K, \rho) \f$ with the forward \f$ F \f$,
        the total vol \f$ \rho \f$ at the strike and the domestic discount
        factor \f$ B_d \f$ to the expiry read off the market
        (fxBlackInputs()).
    */
    struct FxBlackTerms {
        Option::Type type;
        Real strike;
        Date expiry;
        //! In foreign currency; negative for a short position.
        Real notional;
    };

    //! What the value of a European option in a market depends on: \f$ F \f$, \f$ \rho \f$, \f$ B_d
    //! \f$
    struct FxBlackInputs {
        Real forward;
        //! \f$ \sigma\sqrt{T} \f$, the same on any time axis.
        Real totalVol;
        Real discount;
    };

    //! The forward, total vol and domestic discount factor to the expiry, as AnalyticEuropeanEngine
    //! reads them
    FxBlackInputs fxBlackInputs(const FxPairMarket& market, const Date& expiry, Real strike);

    //! The value of a position in a market
    /*! The risk engine (FxRiskEngine) asks a pricer for the value of the
        position in markets changed from a base market (FxMarketChange),
        and differentiates.  A pricer holds the position and whatever it
        reuses across those markets, such as a finite-difference grid; it
        does not hold the changes, which belong to the engine.

        A position whose value is Black at the smile's vol says so
        (blackTerms()), and the engine can then take its derivatives
        analytically, by the chain rule through the Black inputs, rather
        than by repricing.

        Values are in domestic currency, for the position's notional.
    */
    class FxPositionPricer {
      public:
        virtual ~FxPositionPricer() = default;
        //! The value in a market; its as-of date is the evaluation date.
        virtual Real value(const FxPairMarket& market) const = 0;
        //! The European options whose Black values the value is the sum of; none if it is not
        virtual std::vector<FxBlackTerms> blackTerms() const { return {}; }
    };

    //! A European vanilla, priced with Black at the vol of the market's smile at its strike
    class FxBlackVanillaPricer : public FxPositionPricer {
      public:
        FxBlackVanillaPricer(Option::Type type, Real strike, Date expiry, Real notional = 1.0e6);
        //! The option's terms; it must be a European vanilla.
        explicit FxBlackVanillaPricer(const VanillaOption& option, Real notional = 1.0e6);

        Real value(const FxPairMarket& market) const override;
        std::vector<FxBlackTerms> blackTerms() const override { return {terms_}; }
        const FxBlackTerms& terms() const { return terms_; }

      private:
        FxBlackTerms terms_;
    };

    //! A vanilla, European or with early exercise, priced with local vol by finite differences
    /*! Every market with the base market's date is priced on the base
        market's grid, so that a change of the market does not move the
        grid; a market on another date, such as the rolled one, on a grid
        of its own.  An exercise window that opens before a market's date
        opens on that date instead.

        The local vol of a market is its Dupire local vol (localVol());
        FxFrozenLocalVolVanillaPricer freezes it.
    */
    class FxLocalVolVanillaPricer : public FxPositionPricer {
      public:
        /*! \param option            the option; it is not modified.
            \param market            the base market, whose grid every
                                     market on its date is priced on.
            \param notional          in foreign currency.
            \param tGrid             finite-difference time steps.
            \param xGrid             finite-difference spot grid points.
            \param localVolFallback  the vol used where Dupire local vol is
                                     not defined; none by default.
        */
        FxLocalVolVanillaPricer(const VanillaOption& option,
                                FxPairMarket market,
                                Real notional = 1.0e6,
                                Size tGrid = 100,
                                Size xGrid = 100,
                                Volatility localVolFallback = Null<Volatility>());

        Real value(const FxPairMarket& market) const override;

        const FxPairMarket& market() const { return market_; }
        Real notional() const { return notional_; }
        Volatility localVolFallback() const { return localVolFallback_; }

      protected:
        //! The local vol process a market is priced with
        virtual ext::shared_ptr<GeneralizedBlackScholesProcess>
        localVol(const FxPairMarket& market) const;
        const ext::shared_ptr<StrikedTypePayoff>& payoff() const { return payoff_; }
        const ext::shared_ptr<Exercise>& exercise() const { return exercise_; }

      private:
        ext::shared_ptr<FdmMesher> mesher(const FxPairMarket& market) const;

        ext::shared_ptr<StrikedTypePayoff> payoff_;
        ext::shared_ptr<Exercise> exercise_;
        FxPairMarket market_;
        Real notional_;
        Size tGrid_, xGrid_;
        Volatility localVolFallback_;
        mutable ext::shared_ptr<FdmMesher> mesher_;
    };

    //! Local vol frozen in (t, K) at the base market's spot
    /*! The local vol of a market is the Dupire local vol of the market
        moved back to the base spot, sampled on a grid of times and
        strikes and interpolated (FixedLocalVolSurface): with a spot
        change that holds the quotes (FxStickyDeltaDynamics), spot moves
        under an unchanged local vol, the dynamics of local vol; with a
        vol quote change, the local vol is the changed surface's.  A
        market on another date than the base one, such as the rolled one,
        is frozen at its own spot, on a grid of its own.

        The grid's times are spread evenly to the expiry with a point
        either side of each pillar, where local vol steps; its strikes
        spread evenly in log-spot to \c strikeSpread times the mean ATM
        vol times \f$ \sqrt{T} \f$ either side of spot.
    */
    class FxFrozenLocalVolVanillaPricer : public FxLocalVolVanillaPricer {
      public:
        FxFrozenLocalVolVanillaPricer(const VanillaOption& option,
                                      FxPairMarket market,
                                      Real notional = 1.0e6,
                                      Size tGrid = 100,
                                      Size xGrid = 100,
                                      Volatility localVolFallback = Null<Volatility>(),
                                      Size timePoints = 25,
                                      Size strikePoints = 50,
                                      Real strikeSpread = 3.5);

      protected:
        ext::shared_ptr<GeneralizedBlackScholesProcess>
        localVol(const FxPairMarket& market) const override;

      private:
        ext::shared_ptr<FixedLocalVolSurface> frozen(const FxPairMarket& market) const;
        Size timePoints_, strikePoints_;
        Real strikeSpread_;
    };

}

#endif
