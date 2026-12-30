/* -*- mode: c++; tab-width: 4; indent-tabs-mode: nil; c-basic-offset: 4 -*- */

/*
 Copyright (C) 2026 Saanvi Mundra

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

/*! \file iborfallbackcouponpricer.hpp
    \brief pricer for Ibor coupons falling back to compounded overnight rates
*/

#ifndef quantlib_ibor_fallback_coupon_pricer_hpp
#define quantlib_ibor_fallback_coupon_pricer_hpp

#include <ql/cashflows/couponpricer.hpp>
#include <utility>

namespace QuantLib {

    //! pricer for Ibor coupons whose index is discontinued
    /*! Coupons fixing before the cessation date are priced by
        BlackIborCouponPricer.  Coupons fixing on or after that date pay
        the ISDA 2020 fallback rate, that is, the overnight rate compounded
        in arrears over a period of the same tenor as the index, plus a
        fixed spread adjustment.

        For a fixing date \f$ d \f$, the compounding period starts two
        business days before the spot date of the index and ends one index
        tenor later; business days are those of the overnight index.
        Overnight fixings already published are used, and the rest is
        forecast on the curve of the overnight index.  The curve of the Ibor
        index is not needed for these coupons.

        The rate must be published by two business days before the payment
        date.  When it is not, often because of weekends and holidays, the
        coupon pays the latest rate available on that day.  This class
        applies the same rule to short stubs and to coupons fixing in
        arrears.  The rounding of published rates is not reproduced.

        References: Bloomberg, <i>IBOR Fallback Rate Adjustments Rule Book</i>;
        ISDA, <i>Amendments to the 2006 ISDA Definitions to include new IBOR
        fallbacks</i> (Supplement 70).

        \warning Only the rate of the coupon is replaced.  Its indexFixing()
                 method still returns the fixing of the original index, and
                 convexityAdjustment() the difference between the two.

        \warning Caps and floors are not supported on coupons using the
                 fallback rate.  This is not checked for the CapFloor
                 instrument, whose volatility would stop at the original
                 fixing date.
    */
    class IborFallbackCouponPricer : public BlackIborCouponPricer {
      public:
        /*! \param overnightIndex    the index replacing the Ibor rate.
            \param spreadAdjustment  the spread for the tenor of the index;
                                     e.g., 0.0026161 for 3-months USD Libor.
            \param cessationDate     the first date with no Ibor fixing.
            \param paymentCalendar   the calendar for the two business days
                                     before payment; if not given, the fixing
                                     calendar of the Ibor index is used.
            \param publicationLag    the number of business days between an
                                     overnight fixing and its publication;
                                     1 for most indexes, but 0 for those
                                     published on the same day, like Saron.
            \param v                 volatility for optional coupons fixing
                                     before the cessation date.
        */
        IborFallbackCouponPricer(ext::shared_ptr<OvernightIndex> overnightIndex,
                                 Spread spreadAdjustment,
                                 const Date& cessationDate,
                                 Calendar paymentCalendar = Calendar(),
                                 Natural publicationLag = 1,
                                 const Handle<OptionletVolatilityStructure>& v = {});

        //! \name Inspectors
        //@{
        const ext::shared_ptr<OvernightIndex>& overnightIndex() const { return overnightIndex_; }
        Spread spreadAdjustment() const { return spreadAdjustment_; }
        const Date& cessationDate() const { return cessationDate_; }
        const Calendar& paymentCalendar() const { return paymentCalendar_; }
        Natural publicationLag() const { return publicationLag_; }
        //@}

        //! \name Fallback calculations
        //@{
        //! start and end of the compounding period for the given fixing date
        std::pair<Date, Date> compoundingPeriod(const IborIndex& index,
                                                const Date& fixingDate) const;
        //! rate, including the spread adjustment, replacing the given Ibor fixing
        Rate fallbackRate(const IborIndex& index, const Date& fixingDate) const;
        //@}

        //! \name FloatingRateCouponPricer interface
        //@{
        void initialize(const FloatingRateCoupon& coupon) override;
        Rate swapletRate() const override;
        Rate capletRate(Rate effectiveCap) const override;
        Rate floorletRate(Rate effectiveFloor) const override;
        //@}

      private:
        void checkOptionlet() const;
        Date availableRateFixingDate() const;

        ext::shared_ptr<OvernightIndex> overnightIndex_;
        Spread spreadAdjustment_;
        Date cessationDate_;
        Calendar paymentCalendar_;
        Natural publicationLag_;
        bool usesFallback_ = false;
        Date rateFixingDate_;
    };

}

#endif
