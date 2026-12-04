/* -*- mode: c++; tab-width: 4; indent-tabs-mode: nil; c-basic-offset: 4 -*- */

/*
 Copyright (C) 2026 Abdelmalik Berrada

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

/*! \file bmstxohedgeratio.hpp
    \brief Adjusted futures hedge ratio for a European option
*/

#ifndef quantlib_bms_txo_hedge_ratio_hpp
#define quantlib_bms_txo_hedge_ratio_hpp

#include <ql/option.hpp>
#include <array>

namespace QuantLib {

    //! BMS-TXO futures hedge rule for a short European option
    /*! The result is the signed position in futures units per short option unit.
        Multiply by the option multiplier divided by the futures multiplier to
        obtain the number of futures contracts. Both prices use the same units.

        The BMS-TXO study (doi:10.5281/zenodo.24833269) blends the discounted
        Black forward delta at the option's implied volatility with a hedge
        estimated from two forward shocks and a fitted correction. The caller
        supplies the calibration and the market state known at the hedge date.
    */
    class BmsTxoHedgeRatio {
      public:
        struct MarketState {
            Real standardizedMove;   //!< Spot return divided by daily flat volatility.
            Real relativeVolatility; //!< Log of annualized trailing realized vol / flat vol.
            Real volatilityChange;   //!< Five times the change in flat vol / current flat vol.
            Real spotBasis;          //!< (Futures / spot - 1) divided by daily flat volatility.
            Real leverage;           //!< Trailing slope of changes in flat vol on log spot returns.
        };

        /*! Coefficients in the order used by the reference calibration:
            g, g*m, v, h, h*m, g*m*m, g*relativeVolatility, g*volatilityChange,
            h*standardizedMove, v*leverage, g*spotBasis, g*(impliedVol-flatVol).
            Here p is the Black call forward delta divided by the discount factor,
            m = 2*p-1, g is the discounted normal density at the corresponding
            quantile, v = g*sqrt(T) and h = g*(flatVol/sqrt(252))/max(impliedVol*sqrt(T), 0.002).
            The reference daily market state clips relativeVolatility to [-1.5,1.5],
            volatilityChange to [-1.5,1.5], and spotBasis to [-2,2] before calibration.
        */
        using Coefficients = std::array<Real, 12>;

        //! The adjustment weight lies in [0,1]. The published fits use 0.25 or 0.50.
        BmsTxoHedgeRatio(const Coefficients& coefficients, Real adjustmentWeight);

        /*! Both volatilities are annualized. The option must have time left until
            expiry. At zero implied volatility the at-the-money delta is its
            positive-volatility limit. The returned position is capped at +/-1.5.
        */
        Real hedgeRatio(Option::Type type, Real strike, Real forward, Time timeToExpiry,
                        DiscountFactor discount, Volatility impliedVolatility,
                        Volatility flatVolatility, const MarketState& state) const;

      private:
        Coefficients coefficients_;
        Real adjustmentWeight_;
    };

}

#endif
