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

/*! \file fxpairmarket.hpp
    \brief The market of an FX pair on a date: spot, curves, vol quotes and what is built from them
*/

#ifndef quantlib_fx_pair_market_hpp
#define quantlib_fx_pair_market_hpp

#include <ql/experimental/fxslv/conventions/fxpairconventions.hpp>
#include <ql/experimental/fxslv/fxeventvariance.hpp>
#include <ql/experimental/fxslv/fxvariancesurface.hpp>
#include <ql/experimental/fxslv/fxvolsurfacebuilder.hpp>
#include <ql/processes/blackscholesprocess.hpp>
#include <functional>
#include <utility>
#include <vector>

namespace QuantLib {

    //! ATM, risk-reversal and butterfly vols of a smile at one expiry
    /*! The butterflies are smile strangles; risk reversals and butterflies
        are by delta, in the order of the market's quoted deltas.
    */
    struct FxExpiryQuotes {
        Volatility atm;
        std::vector<Volatility> riskReversals, butterflies;
    };

    //! How the vol at a strike moves with the ATM, risk reversals and butterflies of its expiry
    /*! Vol per vol, in the order of the market's quoted deltas, with
        smile-strangle butterflies (see FxPairMarket::localSmileSensitivities()).
        A European vanilla's local vega to a quote is its Black vega times
        the sensitivity.
    */
    struct FxLocalSmileSensitivities {
        Real strike;
        Volatility vol;                   //!< the surface's vol at the strike, as quoted
        Real atm;                         //!< \f$ \partial \sigma(K) / \partial \mathrm{ATM} \f$
        std::vector<Real> riskReversals;  //!< \f$ \partial \sigma(K) / \partial \mathrm{RR}_\delta \f$
        std::vector<Real> butterflies;    //!< \f$ \partial \sigma(K) / \partial \mathrm{BF}_\delta \f$
    };

    //! How FxPairMarket::localSmileSensitivities() finds the fitted smile's response to a quote
    enum class FxSmileSensitivityMethod {
        Refit,           //!< refit the smile to each quote bumped up and down
        ImplicitFunction //!< one fit and its linear response (FxSmileSection::fitSensitivities())
    };

    //! The evaluation date set to a date for the lifetime of the object, and restored
    /*! A market is read and priced on its own date: the roll reads
        today's market on today's date (FxPairMarket::rolled()), and a
        market rolled forward is priced on the date it moves to
        (fxValueOn()).
    */
    class FxEvaluationDateScope {
      public:
        explicit FxEvaluationDateScope(const Date& date);
        ~FxEvaluationDateScope();
        FxEvaluationDateScope(const FxEvaluationDateScope&) = delete;
        FxEvaluationDateScope& operator=(const FxEvaluationDateScope&) = delete;

      private:
        Date saved_;
        bool changed_;
    };

    //! The market of an FX pair on a date
    /*! The pair's market data (spot, foreign and domestic curves, vol
        quotes by tenor and events), its conventions and the choices the
        vol surface is built with, together with what is built from them:
        the vol surface, the forward of any expiry, and the same market on
        the trading-time clock for local vol.  Every forward comes from
        fxSettlementDiscounts() on these curves, so that the surface, the
        processes and any analytics built from this market agree on it.

        The market is immutable: a change of market data is a new market
        (withSpot(), withCurves(), withQuotes(), withEvents(), rolled()),
        so that nothing built from this one goes stale.  It is meant to be
        built by an application's market (e.g. one that bundles several
        pairs and bootstraps their curves consistently, on one
        collateral), and passed to the analytics: surfaces, the P&L
        explain and the greeks.

        What is built is built once, on first use, and shared by copies.
        Dates are fixed: the surface's reference date is the as-of date,
        whatever the evaluation date.  The curves are given; they should
        be fixed-date too, with the as-of date as their reference date,
        as the trading-time clock starts there, and their values must not
        change with the evaluation date either.  A curve bootstrapped from
        rate helpers does: the helpers re-date themselves, so a market
        priced on another date (the roll, for theta) re-bootstraps it on
        other instruments, and later valuations depend on what was priced
        before them.  Freeze such a curve (LazyObject::freeze()) once it
        is built on the as-of date.
    */
    class FxPairMarket {
      public:
        /*! \param asOf          the market's date.
            \param conventions   the pair's conventions.
            \param spot          spot rate, domestic per unit of foreign.
            \param foreignCurve  discount curve of the foreign currency.
            \param domesticCurve discount curve of the domestic currency,
                                 on the same collateral as the foreign one.
            \param quotes        vol quotes, with the tenors and deltas quoted.
            \param events        events with their variances, if any.
            \param config        how the vol surface is built.
        */
        FxPairMarket(const Date& asOf,
                     FxPairConventions conventions,
                     Real spot,
                     Handle<YieldTermStructure> foreignCurve,
                     Handle<YieldTermStructure> domesticCurve,
                     FxVolQuotes quotes,
                     std::vector<FxVolEvent> events = {},
                     FxVolSurfaceConfig config = FxVolSurfaceConfig());

        //! Whether this market is a copy of \c other, sharing its data
        /*! Copies share one immutable block of data, so a copy is the
            same market; one built separately from the same inputs, or
            by a with...() method, is not.
        */
        bool isCopyOf(const FxPairMarket& other) const { return data_ == other.data_; }

        //! \name Market data
        //@{
        const Date& asOf() const { return data_->asOf; }
        const FxPairConventions& conventions() const { return data_->conventions; }
        Real spot() const { return data_->spot->value(); }
        //! The spot, as the quote the curves, surfaces and processes of this market use.
        const Handle<Quote>& spotQuote() const { return data_->spot; }
        const Handle<YieldTermStructure>& foreignCurve() const { return data_->foreignCurve; }
        const Handle<YieldTermStructure>& domesticCurve() const { return data_->domesticCurve; }
        const FxVolQuotes& quotes() const { return data_->quotes; }
        const std::vector<FxVolEvent>& events() const { return data_->events; }
        //! Time of day of the market, on the New York clock, in (0, 1]; 1 is the end of the day
        /*! Events up to it are released (see fxPendingEvents()).  Times
            to expiries are still counted from the as-of date, as dates are
            whole days.
        */
        Real valuationTime() const { return data_->valuationTime; }
        const FxVolSurfaceConfig& config() const { return data_->config; }
        //! The expiries of the quoted vol tenors.
        const std::vector<Date>& pillars() const { return data_->pillars; }
        //@}

        //! \name Forwards
        //@{
        //! Foreign and domestic discount factors from the spot date to the delivery of an expiry.
        std::pair<DiscountFactor, DiscountFactor> settlementDiscounts(const Date& expiry) const;
        //! The settlement forward of an expiry.
        Real forward(const Date& expiry) const;
        //@}

        //! \name Vols
        //@{
        //! The vol surface, on the trading-time axis (see FxVarianceSurface).
        const ext::shared_ptr<FxVarianceSurface>& volSurface() const;
        //! The implied vol of an expiry and strike, per year of calendar time, as quoted.
        Volatility marketVol(const Date& expiry, Real strike) const;
        //! The implied vol of an option expiring at another cut
        /*! See FxVarianceSurface::marketVol(). */
        Volatility marketVol(const Date& expiry, Real strike, const FxExpiryCut& cut) const;
        //! A smile section of the market's model at an expiry, with smile-strangle quotes.
        ext::shared_ptr<FxSmileSection> smileSection(const Date& expiry,
                                                     const FxExpiryQuotes& quotes) const;
        //! The ATM, risk reversals and butterflies of the surface's smile at an expiry.
        /*! Read off the surface at the strikes at which the pair's
            conventions hold at the smile's own vols; the butterflies are
            smile strangles.
        */
        FxExpiryQuotes expiryQuotes(const Date& expiry) const;
        //! How the vols at the strikes move with the quotes of the expiry's own smile
        /*! The smile at an expiry, a pillar's or one interpolated
            between pillars, has quotes (expiryQuotes()) but no parameters
            keyed by them.  A smile of the market's model is fitted to those
            quotes (smileSection()), and the sensitivities are the changes
            in its vols at the strikes per unit move of each quote, found
            as below.  Only the changes are used: the moved smile is the surface's plus the
            change the model predicts,
            \f[
                \sigma(K; q + \delta) = \sigma_{surface}(K)
                    + \sigma_{fit}(K; q + \delta) - \sigma_{fit}(K; q),
            \f]
            so a model that does not reproduce the surface's smile exactly
            leaves its misfit out of the sensitivities, to first order.

            With a model that fits fewer parameters than quotes (SABR, the
            cost models) a bumped quote moves the fitted smile elsewhere
            too, e.g. a 25-delta butterfly the ATM vol: that is the model's
            response, a least-squares one.  With one that fits its quotes
            exactly (SVI) each quote moves the vols only near its own
            strikes.

            These are the sensitivities of a smile on its own: right for
            a European vanilla priced at the surface's vol at its expiry.
            For local vol, or anything that depends on the surface between
            expiries, a quote move has to go through the surface, i.e. the
            pillar quotes, as the bumped greeks do.

            By default (FxSmileSensitivityMethod::ImplicitFunction) the
            smile is fitted once, and its response to each quote is the
            fit's linear response (FxSmileSection::fitSensitivities()):
            the limit of the refits' central differences as the bump goes
            to zero for a smile that fits its quotes, and the first-order
            (Gauss-Newton) response otherwise.  It is cheaper (one fit,
            not \f$ 4n + 2 \f$ for \f$ n \f$ deltas), has no bumped quote
            to fit, and no error of the bump's order; near a model's
            constraints refits can be far from linear in the bump.  \c bump
            is then only the step of the residuals' differences.  It
            needs a model fitted by least squares to its targets: for the
            flat and scaled cost models use
            FxSmileSensitivityMethod::Refit: the smile is refitted to the
            quotes with each one bumped up and down by \c bump, and the
            sensitivities are the central differences of the fits' vols.
            The bumped quotes must then be fitted: a smile at the edge of
            the model's constraints may need a smaller bump.
        */
        std::vector<FxLocalSmileSensitivities>
        localSmileSensitivities(const Date& expiry,
                                const std::vector<Real>& strikes,
                                Volatility bump = 1.0e-3,
                                FxSmileSensitivityMethod method =
                                    FxSmileSensitivityMethod::ImplicitFunction) const;
        //! The sensitivities at one strike.
        FxLocalSmileSensitivities
        localSmileSensitivities(const Date& expiry,
                                Real strike,
                                Volatility bump = 1.0e-3,
                                FxSmileSensitivityMethod method =
                                    FxSmileSensitivityMethod::ImplicitFunction) const;
        //@}

        //! \name The market on the trading-time clock
        /*! Local vol, and the variance and leverage of stochastic local
            vol, follow the variance surface: in calendar time they drop
            over weekends and holidays and spike at events.  On the
            trading-time clock of the surface, its own axis, the same
            market is smooth: the curves here have the same discount
            factor at every date as the given ones, with trading times.
            Prices are those of the calendar-time market for vanillas.
            Model parameters calibrated on it are per year of trading time.
        */
        //@{
        //! The trading-time clock of the surface.
        const Handle<TradingTimeTermStructure>& tradingTime() const;
        //! Year fractions in trading time.
        DayCounter tradingTimeDayCounter() const;
        const Handle<YieldTermStructure>& tradingTimeDomesticCurve() const;
        const Handle<YieldTermStructure>& tradingTimeForeignCurve() const;
        //! A Black process, with the settlement forward, for analytic pricing.
        ext::shared_ptr<GeneralizedBlackScholesProcess> blackProcess() const;
        //! A local-vol process with the settlement forward and Dupire local vol
        /*! Its local vol is an FxLocalVolSurface with the given fallback
            where local vol is not defined; with none, pricing fails there.
            The fallback is the caller's choice, not market data, so each
            call builds a new local vol.
        */
        ext::shared_ptr<GeneralizedBlackScholesProcess>
        localVolProcess(Volatility fallback = Null<Volatility>()) const;
        //@}

        //! \name Other markets
        //@{
        FxPairMarket withSpot(Real spot) const;
        FxPairMarket withCurves(Handle<YieldTermStructure> foreignCurve,
                                Handle<YieldTermStructure> domesticCurve) const;
        FxPairMarket withQuotes(FxVolQuotes quotes) const;
        FxPairMarket withEvents(std::vector<FxVolEvent> events) const;
        //! The same market at another time of day, which can release or restore events.
        FxPairMarket withValuationTime(Real valuationTime) const;
        //! The same market, its butterflies converted to smile strangles
        /*! Broker strangles are not points on the smile: the smile points
            are read off each pillar's calibrated smile.  Smile strangles
            from different markets can be combined, broker ones cannot.
        */
        FxPairMarket smileStrangles() const;
        //! The market rolled to the next date
        /*! The spot rolls along today's forward to the next spot date and
            the curves are today's, implied from the next date
            (ImpliedTermStructure), so every forward to a delivery date is
            unchanged, whether the curves float with the evaluation date or
            were built at a fixed one.  For each tenor and each point of the smile (ATM,
            and the calls and puts at the deltas), the total variance net
            of the pending events is divided by the eventless trading time
            to the pillar; this eventless vol is held for the tenor, and
            the events still pending at the next pillar are added back.
            Both markets are at the same time of day (valuationTime()).
            The quotes returned are smile strangles.

            Today's market is read on its own date, whatever the evaluation
            date (FxEvaluationDateScope); the market returned is priced on
            the next date, e.g. by fxValueOn().
        */
        FxPairMarket rolled(const Date& next) const;
        //! The market moved to the next date with the variance between fixed dates held
        /*! As rolled(), but for each point of the smile the eventless
            variance from the next date to each of its pillars is today's
            between the two dates: today's to the pillar less today's to
            the next date, read off today's eventless variance, linear in
            trading time between today's pillars.  So the variance left
            to a fixed date only falls, by the variance of the time that
            has passed (and of the events released), and an option's
            change of value over it is its decay; rolled() less
            decayed() is the roll-down, the move of the fixed dates along
            the tenors' vols (FxDecayChange, FxRollDownChange).
        */
        FxPairMarket decayed(const Date& next) const;
        //@}

      private:
        struct Data {
            Date asOf;
            FxPairConventions conventions;
            Handle<Quote> spot;
            Handle<YieldTermStructure> foreignCurve, domesticCurve;
            FxVolQuotes quotes;
            std::vector<FxVolEvent> events;
            FxVolSurfaceConfig config;
            std::vector<Date> pillars;
            Real valuationTime = 1.0;
        };
        // what is built from the data, on first use
        struct Built {
            ext::shared_ptr<FxVarianceSurface> surface;
            bool tradingTimeBuilt = false;
            Handle<YieldTermStructure> ttDomestic, ttForeign;
        };
        FxPairMarket(Data data);
        void buildTradingTime() const;
        // ATM and the call and put at each delta of a pillar's smile
        std::vector<Volatility> smilePoints(Size pillar) const;
        // rolled() holding the tenors' vols, or decayed()
        FxPairMarket rolledTo(const Date& next, bool holdTenors) const;
        // a smile section of the market's model and conventions at an expiry
        std::vector<FxLocalSmileSensitivities>
        implicitSmileSensitivities(const Date& expiry,
                                   const FxExpiryQuotes& base,
                                   const std::vector<Real>& strikes,
                                   Volatility bump) const;
        ext::shared_ptr<FxSmileSection> section(const FxPairConventions& conventions,
                                                const Date& expiry,
                                                Volatility atm,
                                                const std::vector<Volatility>& riskReversals,
                                                const std::vector<Volatility>& butterflies) const;
        // smile-strangle quotes from the smile points of each pillar
        FxVolQuotes quotesFromPoints(const std::vector<std::vector<Volatility>>& points) const;

        ext::shared_ptr<const Data> data_;
        ext::shared_ptr<Built> built_;
    };

    namespace detail {

        //! The ATM, risk reversals and butterflies of a smile at an expiry of the market, at a spot
        /*! As FxPairMarket::expiryQuotes(), on the smile of the given total
            vol \f$ \sigma\sqrt{\tau} \f$ by strike rather than the
            surface's, and at the given spot with the market's curves.
        */
        FxExpiryQuotes fxSmileQuotes(const FxPairMarket& market,
                                     const Date& expiry,
                                     Real spot,
                                     const std::function<Real(Real)>& totalVol);

    }

}

#endif
