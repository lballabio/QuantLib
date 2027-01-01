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

/*! \file fxvolquotesensitivities.hpp
    \brief How an FX vol surface moves with its quotes, built once per quote
*/

#ifndef quantlib_fx_vol_quote_sensitivities_hpp
#define quantlib_fx_vol_quote_sensitivities_hpp

#include <ql/experimental/fxslv/fxpairmarket.hpp>
#include <ql/instruments/vanillaoption.hpp>
#include <string>
#include <vector>

namespace QuantLib {

    //! A direction in which to move a pair's vol quotes
    /*! The quotes move to \f$ q + \epsilon\,d \f$ for a step size
        \f$ \epsilon \f$, with the direction holding \f$ d \f$ in the
        shape of the market's quotes (its tenors and deltas are those
        of the market's). A single quote, a parallel shift of the ATMs,
        or a weighted shift of the risk reversals are all directions.
    */
    struct FxVolQuoteShift {
        std::string name;
        FxVolQuotes direction;
        //! The quotes moved by \c size in this direction.
        FxVolQuotes applied(const FxVolQuotes& quotes, Real size) const;
    };

    //! No move: the shape of the market's quotes with every entry zero
    FxVolQuoteShift fxZeroVolQuoteShift(const FxPairMarket& market, std::string name = "");

    //! How far each tenor moves when the reference tenor moves by one
    /*! By \f$ (T_{ref}/T)^p \f$: with the market convention of
        \f$ p = 1/2 \f$, tenors shorter than the reference move by more
        and longer ones by less; with \f$ p = 0 \f$ all move alike.  The
        size of a shift, and so a greek along it, is that of the reference
        tenor: under \f$ p = 1/2 \f$ a vega per vol of the 1Y is
        \f$ \sqrt{12} \f$ times the one per vol of the 1M, and a volga
        12 times.

        \f$ T_{ref} \f$ is the tenor in years (1/12 for 1M) and
        \f$ T \f$ the pillar's Actual/365 (Fixed) time, so the weight of
        the reference pillar itself is 1 up to its day count.
    */
    class FxTenorWeighting {
      public:
        //! Per move of the 1M, by the square root of time
        FxTenorWeighting() : FxTenorWeighting(Period(1, Months)) {}
        //! \param reference  in months or years.
        explicit FxTenorWeighting(const Period& reference, Real exponent = 0.5);
        //! Every tenor by the same amount
        static FxTenorWeighting parallel();

        const Period& reference() const { return reference_; }
        Real exponent() const { return exponent_; }
        //! The move of a tenor at time \c t, in years
        Real weight(Time t) const;
        //! "1M", "parallel", or with an exponent other than 1/2 e.g. "1M, T^-0.3"
        std::string name() const;

      private:
        Period reference_;
        Real exponent_;
    };

    //! The weightings of the ATM, risk-reversal and butterfly shifts
    struct FxVolQuoteWeightings {
        FxTenorWeighting atm, riskReversals, butterflies;
    };

    //! The ATM quotes by their tenors' weights (the shift of FxVanillaGreeks::vega)
    /*! Named with its weighting, as the other two: "ATM (1M)", "ATM (parallel)". */
    FxVolQuoteShift fxAtmShift(const FxPairMarket& market,
                               const FxTenorWeighting& weighting = FxTenorWeighting());
    //! The risk reversals of every delta likewise (the shift of FxVanillaGreeks::rega)
    FxVolQuoteShift fxRiskReversalShift(const FxPairMarket& market,
                                        const FxTenorWeighting& weighting = FxTenorWeighting());
    //! The butterflies of every delta likewise (the shift of FxVanillaGreeks::sega)
    FxVolQuoteShift fxButterflyShift(const FxPairMarket& market,
                                     const FxTenorWeighting& weighting = FxTenorWeighting());
    //! One shift per quote: each tenor's ATM, then its risk reversals and butterflies by delta
    /*! Named e.g. "3M ATM", "3M 25RR", "6M 10BF". */
    std::vector<FxVolQuoteShift> fxBucketedShifts(const FxPairMarket& market);

    //! How the vols of a pair's surface move with its quotes
    /*! For each shift (FxVolQuoteShift), the market with its quotes moved
        up and down by the shift's step is built once, the first time it
        is needed, and kept: the surface's response to a quote is then
        read at any expiry and strike, for any number of positions,
        without rebuilding.  Building the markets is the cost; reading
        them is a lookup.

        The sensitivities are of the total vol \f$ \hat\sigma(T, K) =
        \sigma\sqrt{\tau} \f$, the same on any time axis, by central
        differences over the moved markets.  Unlike
        FxPairMarket::localSmileSensitivities(), which moves one expiry's
        smile on its own, these go through the surface: a pillar quote
        moves the vols between pillars as the surface interpolates them.

        A European vanilla priced with Black on the smile (as by
        FxBlackVanillaPricer) then has the vega to each shift of
        vanillaVegas(): its Black vega times the sensitivity.
    */
    class FxVolQuoteSensitivities {
      public:
        /*! \param market  the market the shifts move.
            \param shifts  the directions; see fxBucketedShifts().
            \param steps   the step of each shift's central difference,
                           or a single step for all of them.
        */
        FxVolQuoteSensitivities(FxPairMarket market,
                                std::vector<FxVolQuoteShift> shifts,
                                std::vector<Real> steps = {1.0e-3});

        const FxPairMarket& market() const { return market_; }
        Size size() const { return shifts_.size(); }
        const FxVolQuoteShift& shift(Size i) const;
        Real step(Size i) const;

        //! The market with shift \c i applied at plus (or minus) its step, built once
        const FxPairMarket& shifted(Size i, bool up) const;
        //! The total vol at the expiry and strike in a market
        static Real totalVol(const FxPairMarket& market, const Date& expiry, Real strike);

        //! \f$ \partial\hat\sigma(T, K)/\partial\epsilon \f$ for shift \c i
        Real totalVolSensitivity(Size i, const Date& expiry, Real strike) const;
        //! \f$ \partial^2\hat\sigma(T, K)/\partial\epsilon^2 \f$ for shift \c i
        Real totalVolConvexity(Size i, const Date& expiry, Real strike) const;
        //! The sensitivities to every shift.
        std::vector<Real> totalVolSensitivities(const Date& expiry, Real strike) const;

        //! The vega of a European vanilla to each shift
        /*! Black vega in the total vol times totalVolSensitivity(), in
            domestic currency per 0.01 of each shift (e.g. per 1% of a
            quote) for a notional in foreign currency.
        */
        std::vector<Real> vanillaVegas(const VanillaOption& option, Real notional = 1.0) const;

      private:
        FxPairMarket market_;
        std::vector<FxVolQuoteShift> shifts_;
        std::vector<Real> steps_;
        mutable std::vector<std::vector<FxPairMarket>> shifted_; // [i] = {down, up} once built
    };

}

#endif
