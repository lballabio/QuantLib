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

/*! \file fxpairconventions.hpp
    \brief The conventions of an FX pair: settlement, expiry cut and vol quoting
*/

#ifndef quantlib_fx_pair_conventions_hpp
#define quantlib_fx_pair_conventions_hpp

#include <ql/experimental/fxslv/conventions/fxexpirycut.hpp>
#include <ql/experimental/fxslv/conventions/fxsettlementconvention.hpp>
#include <ql/experimental/fxslv/conventions/fxtenorexpiry.hpp>
#include <ql/experimental/fxslv/smilesections/fxsmilequotes.hpp>
#include <ql/quotes/deltavolquote.hpp>
#include <string>
#include <utility>

namespace QuantLib {

    //! The conventions of an FX pair
    /*! How a pair settles and how its vols are quoted, held in one object
        per pair: the spot and delivery dates, the expiry cut, and the
        delta, ATM and butterfly conventions of the vol quotes.

        The delta convention can change with the tenor: e.g. EUR/USD is
        quoted in spot delta up to 1Y and forward delta beyond, USD/JPY in
        premium-adjusted spot then premium-adjusted forward delta.  The ATM
        convention needs no such switch: the delta-neutral and ATM-forward
        strikes are the same under spot and forward deltas.

        Which tenors and deltas are quoted is market data, decided at run
        time, not a convention: see FxVolQuotes.
        Modelling choices, such as the smile model or the trading-time
        weight of holidays, are not conventions either: see
        FxVolSurfaceConfig.

        The pair is foreign/domestic: the spot is the price of a unit of
        foreign currency in domestic currency, e.g. EUR/USD at 1.08.
    */
    class FxPairConventions {
      public:
        /*! \param foreignCurrency  code of the foreign (base) currency, e.g. "EUR".
            \param domesticCurrency code of the domestic (quote) currency, e.g. "USD".
            \param settlement       spot lag and joint calendar of the pair.
            \param cut              expiry cut of the quoted options.
            \param deltaType        delta convention of the vol quotes.
            \param atmType          ATM convention of the vol quotes.
            \param flyType          whether butterflies are smile or broker strangles.

            The delta convention is the same at every tenor.
        */
        FxPairConventions(std::string foreignCurrency,
                          std::string domesticCurrency,
                          FxSettleConvention settlement,
                          FxExpiryCut cut,
                          DeltaVolQuote::DeltaType deltaType,
                          DeltaVolQuote::AtmType atmType,
                          FxRrBfQuotes::FlyType flyType)
        : FxPairConventions(std::move(foreignCurrency), std::move(domesticCurrency),
                            std::move(settlement), cut, deltaType, atmType, flyType, deltaType) {}

        /*! As above, with the delta convention of the quotes beyond a tenor.

            \param longDatedDeltaType delta convention of tenors beyond \c longDatedAfter.
            \param longDatedAfter     the longest tenor in \c deltaType; an expiry
                                      after its expiry date is long-dated.
        */
        FxPairConventions(std::string foreignCurrency,
                          std::string domesticCurrency,
                          FxSettleConvention settlement,
                          FxExpiryCut cut,
                          DeltaVolQuote::DeltaType deltaType,
                          DeltaVolQuote::AtmType atmType,
                          FxRrBfQuotes::FlyType flyType,
                          DeltaVolQuote::DeltaType longDatedDeltaType,
                          const Period& longDatedAfter = 1 * Years)
        : foreignCurrency_(std::move(foreignCurrency)),
          domesticCurrency_(std::move(domesticCurrency)), settlement_(std::move(settlement)),
          cut_(cut), deltaType_(deltaType), atmType_(atmType), flyType_(flyType),
          longDatedDeltaType_(longDatedDeltaType), longDatedAfter_(longDatedAfter) {
            QL_REQUIRE(!foreignCurrency_.empty() && !domesticCurrency_.empty(),
                       "the currencies of an FX pair must be given");
            QL_REQUIRE(foreignCurrency_ != domesticCurrency_,
                       "an FX pair needs two currencies, not " << foreignCurrency_ << " twice");
            QL_REQUIRE(longDatedAfter_.length() > 0,
                       "the long-dated tenor must be positive, got " << longDatedAfter_);
            // premium adjustment is a matter of the premium currency, not the tenor
            auto adjusted = [](DeltaVolQuote::DeltaType t) {
                return t == DeltaVolQuote::PaSpot || t == DeltaVolQuote::PaFwd;
            };
            QL_REQUIRE(adjusted(deltaType_) == adjusted(longDatedDeltaType_),
                       "short- and long-dated deltas must both be premium-adjusted or both not");
        }

        //! \name Inspectors
        //@{
        const std::string& foreignCurrency() const { return foreignCurrency_; }
        const std::string& domesticCurrency() const { return domesticCurrency_; }
        //! The pair's name, e.g. "EURUSD".
        std::string name() const { return foreignCurrency_ + domesticCurrency_; }
        const FxSettleConvention& settlement() const { return settlement_; }
        const FxExpiryCut& cut() const { return cut_; }
        //! Delta convention up to longDatedAfter().
        DeltaVolQuote::DeltaType deltaType() const { return deltaType_; }
        //! Delta convention beyond longDatedAfter().
        DeltaVolQuote::DeltaType longDatedDeltaType() const { return longDatedDeltaType_; }
        const Period& longDatedAfter() const { return longDatedAfter_; }
        //! Delta convention of an expiry, for quotes of the given trade date.
        DeltaVolQuote::DeltaType deltaType(const Date& tradeDate, const Date& expiry) const {
            if (longDatedDeltaType_ == deltaType_)
                return deltaType_;
            return expiry > fxExpiryDate(tradeDate, longDatedAfter_, settlement_) ?
                       longDatedDeltaType_ :
                       deltaType_;
        }
        DeltaVolQuote::AtmType atmType() const { return atmType_; }
        FxRrBfQuotes::FlyType flyType() const { return flyType_; }
        //@}

        //! The same conventions with butterflies of the given type.
        FxPairConventions withFlyType(FxRrBfQuotes::FlyType flyType) const {
            FxPairConventions result = *this;
            result.flyType_ = flyType;
            return result;
        }

      private:
        std::string foreignCurrency_, domesticCurrency_;
        FxSettleConvention settlement_;
        FxExpiryCut cut_;
        DeltaVolQuote::DeltaType deltaType_;
        DeltaVolQuote::AtmType atmType_;
        FxRrBfQuotes::FlyType flyType_;
        DeltaVolQuote::DeltaType longDatedDeltaType_;
        Period longDatedAfter_;
    };

}

#endif
