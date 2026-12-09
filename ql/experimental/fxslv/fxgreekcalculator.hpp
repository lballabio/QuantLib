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

/*! \file fxgreekcalculator.hpp
    \brief Fast paths for the greeks of FX vanillas, with bumping as the fallback
*/

#ifndef quantlib_fx_greek_calculator_hpp
#define quantlib_fx_greek_calculator_hpp

#include <ql/experimental/fxslv/fxgreekmodel.hpp>
#include <ql/experimental/fxslv/fxvolquotesensitivities.hpp>
#include <string>

namespace QuantLib {

    //! The bumps of FxVanillaBumpRisk (see its constructor)
    struct FxGreekBumps {
        Real spot;         //!< relative spot bump
        Real vol;          //!< parallel ATM vol bump
        Real riskReversal; //!< 1M risk-reversal bump of fxRiskReversalShift()
        Real butterfly;    //!< 1M butterfly bump of fxButterflyShift()
    };

    //! The greeks of a position at fixed spot, for the notional
    /*! The value and theta in domestic currency; vega and volga per unit
        of the parallel ATM shift (fxParallelAtmShift()); rega and sega
        per risk-reversal and butterfly bump (FxGreekBumps), i.e. half the
        difference of the values with the quotes moved up and down.
    */
    struct FxSmileGreeks {
        Real value, vega, volga, theta, rega, sega;
    };

    //! An optional fast path for some of the greeks of FxVanillaBumpRisk
    /*! A calculator declares what it handles, for each half of the
        greeks: those at fixed spot (handlesSmileGreeks()) and the spot
        greeks of a model (handlesSpotGreeks()).  FxVanillaBumpRisk asks
        its calculators in turn and bumps whatever none of them handles,
        so a calculator need only be right where it says it is: it must
        give the bumped greeks, to the accuracy of their finite
        differences, wherever it handles them.
    */
    class FxVanillaGreekCalculator {
      public:
        virtual ~FxVanillaGreekCalculator() = default;
        virtual std::string name() const = 0;

        //! Whether it gives the greeks at fixed spot of the repricer's position
        virtual bool handlesSmileGreeks(const FxVanillaRepricer&, const FxGreekBumps&) const {
            return false;
        }
        //! Whether it gives the spot greeks of the position under the model
        virtual bool handlesSpotGreeks(const FxVanillaRepricer&,
                                       const FxGreekModel&,
                                       const FxGreekBumps&) const {
            return false;
        }

        //! The greeks at fixed spot; only where handlesSmileGreeks().
        virtual FxSmileGreeks smileGreeks(const FxVanillaRepricer& pricer,
                                          const FxGreekBumps& bumps) const;
        //! The spot greeks under the model; only where handlesSpotGreeks().
        virtual FxSpotGreeks spotGreeks(const FxVanillaRepricer& pricer,
                                        const FxGreekModel& model,
                                        const FxGreekBumps& bumps) const;
    };

    //! Black on the smile, the bumped surfaces built once and shared between positions
    /*! For European plain vanillas on one market, priced as
        FxVanillaBumpRisk prices them: Black at the surface's vol at the
        strike.  The markets the greeks at fixed spot need (the quotes
        shifted by each bump, and the market rolled to the next business
        day) are built once, by the calculator, and every position reads
        its vols from them: the cost of a position is a few Black
        formulas, where bumping rebuilds the surface for each.

        The greeks are the bumped ones:
        - at fixed spot, the values on the shifted and rolled markets,
          the same markets bumping builds;
        - sticky strike's spot greeks, Black's analytic delta and gamma,
          and vanna from the change of delta on the vol-shifted markets;
        - sticky delta's, from strikes rather than spots: the quote
          conventions are invariant to scaling spot and strikes together,
          so the value at the bumped spot \f$ S(1 + h) \f$ is
          \f$ (1 + h)\,C(K/(1 + h)) \f$ on today's smile, with no rebuild.

        Other models (frozen local vol, smile dynamics), early exercise,
        other payoffs, other markets and other bumps are left to bumping.
    */
    class FxBlackGreekCalculator : public FxVanillaGreekCalculator {
      public:
        //! The bumps must be those of the FxVanillaBumpRisk it serves.
        explicit FxBlackGreekCalculator(const FxPairMarket& market,
                                        Real volBump = 0.01,
                                        Real riskReversalBump = 0.001,
                                        Real butterflyBump = 0.001);
        std::string name() const override { return "Black on shared surfaces"; }

        bool handlesSmileGreeks(const FxVanillaRepricer& pricer,
                                const FxGreekBumps& bumps) const override;
        bool handlesSpotGreeks(const FxVanillaRepricer& pricer,
                               const FxGreekModel& model,
                               const FxGreekBumps& bumps) const override;
        FxSmileGreeks smileGreeks(const FxVanillaRepricer& pricer,
                                  const FxGreekBumps& bumps) const override;
        FxSpotGreeks spotGreeks(const FxVanillaRepricer& pricer,
                                const FxGreekModel& model,
                                const FxGreekBumps& bumps) const override;

        //! The shifted markets: the parallel ATM, risk-reversal and butterfly shifts.
        const FxVolQuoteSensitivities& sensitivities() const { return sensitivities_; }

      private:
        bool handlesPosition(const FxVanillaRepricer& pricer) const;
        // the market rolled to its next business day, built once
        const FxPairMarket& rolled(const Date& next) const;

        FxVolQuoteSensitivities sensitivities_;
        mutable std::vector<FxPairMarket> rolled_;
    };

}

#endif
